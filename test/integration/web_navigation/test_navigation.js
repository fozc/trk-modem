/* Run with node test/integration/web_navigation/test_navigation.js. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const zlib = require('node:zlib');

async function checkPage(html, label) {
    const elements = new Map();
    const menu = [];
    const notices = [];
    function element() {
        const classes = new Set();
        return {
            innerHTML: '', textContent: '', className: '', value: '',
            dataset: {}, style: {},
            classList: {
                add: name => classes.add(name),
                remove: name => classes.delete(name),
                contains: name => classes.has(name),
                toggle(name, active) {
                    if (active) classes.add(name);
                    else classes.delete(name);
                }
            },
            querySelectorAll: () => [],
            querySelector: () => null,
            addEventListener() {}, focus() {},
            remove() { this.removed = true; },
            appendChild(child) {
                notices.push(child);
                if (child.id) elements.set(child.id, child);
            }
        };
    }
    const document = {
        getElementById(id) {
            if (!elements.has(id)) elements.set(id, element());
            return elements.get(id);
        },
        querySelectorAll: selector => selector === '.mi' ? menu : [],
        querySelector: () => null,
        createElement: element,
        addEventListener() {},
        body: element(), documentElement: {}
    };
    const scheduledTimers = [];
    const storage = new Map();
    const window = {addEventListener() {}};
    const context = vm.createContext({
        window,
        document, console,
        localStorage: {getItem: () => 'tr', setItem() {}},
        sessionStorage: {getItem: key => storage.get(key) ?? null,
            setItem: (key, value) => storage.set(key, value),
            removeItem: key => storage.delete(key)},
        setTimeout: (callback, delay) => {scheduledTimers.push({callback, delay});return 1;}, clearTimeout() {}, AbortController,
        fetch: async () => ({ok: true, status: 200, json: async () => ({})})
    });
    const script = html.match(/<script[^>]*>([\s\S]*?)<\/script>/i)[1];
    vm.runInContext(script.replace(/init\(\);\s*$/, ''), context);
    const run = code => vm.runInContext(code, context);
    const body = () => document.getElementById('body').innerHTML;
    assert.ok(!html.includes('startup-progress'),
        'the main page must not contain the experimental progress bar');
    run('init()');
    assert.equal(document.getElementById('initialLoading').removed, true);
    assert.equal(document.getElementById('loginModal').style.display, 'flex');
    const freshToken = '0123456789abcdef0123456789abcdef';
    storage.set('sessionToken', freshToken);
    storage.set('sessionRole', 'admin');
    window.pageSession = {token: freshToken, role: 'admin'};
    run('init()');
    assert.equal(document.getElementById('loginModal').style.display, 'none');
    assert.equal(window.pageSession, undefined, 'handoff must be consumed once');
    run('init()');
    assert.equal(document.getElementById('loginModal').style.display, 'flex',
        'direct entry must prompt even with a previously stored token');
    window.pageSession = {token: 'wrong', role: 'admin'};
    run('init()');
    assert.equal(document.getElementById('loginModal').style.display, 'flex');
    storage.set('sessionRole', 'user');
    window.pageSession = {token: freshToken, role: 'user'};
    run('init()');
    assert.equal(run('curId'), 'board', 'user starts on a readable status page');
    storage.clear();
    run("s_sessionToken=null;s_role='admin';");
    console.log('PASS:', label,
        '- direct login, one-time loading page handoff, invalid handoff');
    for (const id of ['iec104', 'modbus', 'rf', 'rfmon', 'board',
                      'iec-faults', 'syslogs', 'device', 'terminal']) {
        const item = element();
        item.dataset.id = id;
        menu.push(item);
    }
    for (const language of ['tr', 'en']) {
        run(`LNG = '${language}';`);
        const replacementGuide = run('renderRf({})');
        for (const text of language === 'tr'
            ? ['aynı saha ziyareti sırasında', 'state=1', 'fault count=0', 'Boot_Counter', 'Kaydet bu AY’leri yeniden başlatmaz']
            : ['same visit', 'state=1', 'fault count=0', 'Boot_Counter', 'Save does not perform']) {
            assert.ok(replacementGuide.includes(text), text);
        }
        assert.ok(replacementGuide.includes(language === 'tr'
            ? 'bölgesini değiştirmeyin' : 'Do not change the zone'));
        const registerMap = {
            AddressBase:40000,FeederBase:40000,FeederStride:1000,
            FeederCount:4,FeederQualityOffset:0,
            PhaseOffset:4,PhaseStride:24,PhaseCount:3,
            TempOffset:100,PermOffset:500,FaultRecords:15,
            RecordStride:8,TempCountOffset:76,PermCountOffset:79,
            Phase:[['anlik_akim',1,2,'FLOAT32','A'],['enerji_varyok',5,1,'UINT16','0/1']],
            Record:[['ariza_akimi',0,2,'FLOAT32','A'],['zaman',6,2,'UINT32','Unix s']],
            System:[['rtc_unix',49006,2,'UINT32','Unix s']],
            Power:[['battery_ma',49214,1,'INT16','mA']],
            Bms:[['cell_voltage_mv',49345,16,'UINT16','mV']],
            Gsm:[['gsm_state',49400,1,'UINT16','']],
            Control:[['battery_warning',50000,1,'UINT16',''],['modem_reset',50001,1,'UINT16','1'],['relay1',50002,1,'UINT16','0/1'],['relay2',50003,1,'UINT16','0/1']]
        };
        const emittedMapPath=path.resolve(__dirname,'../../build/modbus-map-web/metadata.json');
        if(fs.existsSync(emittedMapPath)){
            const emittedMap=JSON.parse(fs.readFileSync(emittedMapPath,'utf8'));
            context.emittedMap=emittedMap;
            for(const group of ['Phase','Record','System','Power','Bms','Gsm','Control']){
                for(const field of emittedMap[group]){
                    assert.notEqual(run('t('+JSON.stringify('mb_'+field[0])+')'),'mb_'+field[0]);
                }
            }
            assert.ok(run('renderModbus({RegisterMap:emittedMap})').includes('40005–40006'));
        }
        context.registerMap=registerMap;
        const modbusPage=run('renderModbus({CihazID:37,BaudRate:19200,RegisterMap:registerMap})');
        assert.ok(modbusPage.includes(language==='tr'?'Register adresleri':'Register addresses'));
        assert.ok(modbusPage.includes('40005–40006'));
        assert.ok(modbusPage.includes('<td>5–6</td>'));
        assert.ok(!modbusPage.includes('data-id="mod"'));
        assert.ok(!modbusPage.includes('Sabit Register Haritası'));
        assert.ok(!modbusPage.includes('Compile-time'));
        assert.ok(!modbusPage.slice(modbusPage.indexOf('mod-map-block')).includes('data-dirty'));
        const recordRows=run("modbusMapRows(registerMap,'feeder:3',2,'perm',14)");
        assert.equal(recordRows.find(row=>row.field==='ariza_akimi').address,43852);
        assert.equal(recordRows.find(row=>row.field==='zaman').address,43858);
        const controls=run("buildModbusMapTable(registerMap,'Control')");
        assert.ok(controls.includes('10001'));
        assert.ok(controls.includes('FC06 = 1'));
        assert.ok(controls.includes('10002'));
        assert.ok(controls.includes('10003'));
        assert.ok(controls.includes('0=OFF, 1=ON'));
        assert.ok(controls.includes('FC03 /'));
        assert.ok(!controls.includes('<button'));
        const bmsTable=run("buildModbusMapTable(registerMap,'Bms')");
        assert.ok(bmsTable.includes('49345–49360'));
        assert.ok(bmsTable.includes('UINT16 × 16'));
        assert.ok(run('renderModbus({})').includes(run("t('modMapUnavailable')")));
        registerMap.FeederBase=41000;
        assert.ok(run("buildModbusMapTable(registerMap,'feeder:0')").includes('41005–41006'));
        registerMap.FeederBase=40000;
        run('pageCache.modbus={CihazID:37,BaudRate:19200,RegisterMap:registerMap};');
        document.getElementById('mod-map-block').value='Power';
        document.getElementById('mod-map-phase').value='0';
        document.getElementById('mod-map-view').value='live';
        document.getElementById('mod-map-record').value='0';
        run('updateModbusMap()');
        assert.equal(document.getElementById('mod-map-feeder-controls').style.display,'none');
        assert.ok(document.getElementById('mod-map-table').innerHTML.includes('49214'));
        document.getElementById('mod-map-block').value='feeder:3';
        document.getElementById('mod-map-phase').value='2';
        document.getElementById('mod-map-view').value='perm';
        document.getElementById('mod-map-record').value='14';
        run('updateModbusMap()');
        assert.ok(document.getElementById('mod-map-table').innerHTML.includes('43852–43853'));
        document.getElementById('mod-CihazID').value='37';
        document.getElementById('mod-BaudRate').value='19200';
        document.getElementById('mod-StopBits').value='2';
        assert.equal(JSON.stringify(run("extractPage('modbus')")),JSON.stringify({CihazID:37,StopBits:2,BaudRate:19200}));
        const rfMonitor = run(`buildRfMonitorTable({Phases:[
            {HasData:true,Eui64:'00124B0038C9F1CB',Online:true,
             Live:{RSSI:-128,Temp:300,Irms:1.25,VTrip:32,VRec:13,Flags:2},
             Trip:{InstantAmps:99.25},TripFailedAlarm:true,TripFailureLatched:true},
            {HasData:false},{HasData:false}]})`);
        assert.ok(rfMonitor.includes('00124B0038C9F1CB'));
        assert.ok(rfMonitor.includes('-128'));
        assert.ok(rfMonitor.includes('300'));
        assert.ok(rfMonitor.includes('1.250'));
        assert.ok(rfMonitor.includes('99.250 A'),'keep physical trip current');
        const energyLabel = run("t('catEnerji')");
        const loadLabel = run("t('catLoad')");
        assert.ok(rfMonitor.includes(`<td>${energyLabel}</td><td>${run("t('absent')")}</td>`));
        assert.ok(rfMonitor.includes(`<td>${loadLabel}</td><td>${run("t('present')")}</td>`));
        for (const phase of [
            '{HasData:true,Online:false,Live:{Flags:3}}',
            '{HasData:true,Online:true,UptimeStalled:true,Live:{Flags:3}}',
            '{HasData:true,Online:true,Live:null}',
            '{HasData:true,Online:true,Live:{Flags:null}}',
            '{HasData:true,Online:true,Live:{Flags:256}}',
            '{HasData:false,Online:true,Live:{Flags:3}}'
        ]) {
            const unavailable = run(`buildRfMonitorTable({Phases:[${phase}]})`);
            assert.ok(unavailable.includes(`<td>${energyLabel}</td><td>${run("t('notAvailable')")}</td>`));
            assert.ok(unavailable.includes(`<td>${loadLabel}</td><td>${run("t('notAvailable')")}</td>`));
        }
        assert.ok(!rfMonitor.includes('5V DC'));
        assert.ok(!rfMonitor.includes('LQI'));
        assert.ok(!rfMonitor.includes('undefined'));
        for(const raw of ['SEQ','FSM','Halka sarma','Log wrap','Açılış sayacı','Boot counter','Anomali','Anomaly','Live.FaultCount'])
            assert.ok(!rfMonitor.includes(raw),'raw RF diagnostic removed: '+raw);
        const alarmWithoutLive=run(`buildRfMonitorTable({Phases:[{HasData:false,TripFailedAlarm:true,TripFailureLatched:true}]})`);
        assert.ok(alarmWithoutLive.includes(run("t('alarmActive')")));
        assert.ok(alarmWithoutLive.includes(run("t('ackRequired')")));
        assert.ok(run('fmtEpoch(1700000000)').endsWith(' UTC'));
        assert.equal(run('fmtEpoch(0)'),run("t('timeUnavailable')"));
        assert.ok(run('iecFaultRanges(1,{TemporaryFaultBase:[0,101000],PermanentFaultBase:[0,201000]})').includes('101180–101359'));
        assert.ok(!run('iecFaultRanges(1,{TemporaryFaultBase:[0,0]})').includes('180–359'));
        assert.match(run("renderDevice({SimKartAPNSifresi:'secret'})"),/id="dev-SimKartAPNSifresi"[^>]*type="password"/);
        assert.ok(run('renderTerminal()').includes(run("t('consoleHelp')")));
        assert.ok(run('renderModbusMap(null)').includes(run("t('modMapUnavailable')")));
        assert.equal(run('modbusErrorText(0)'),run("t('modbusNoError')"));
        assert.ok(run('modbusErrorText(2)').includes(run("t('exception2')")));

        const countsTable=run(`buildRfMonitorTable({Phases:[],
            FaultCountsSinceStartup:{Permanent:1,Temporary:2,Uncertain:3}})`);
        assert.ok(countsTable.includes(language==='tr'
            ? 'kalıcı 1, geçici 2, belirsiz 3'
            : 'permanent 1, temporary 2, uncertain 3'));
        assert.ok(countsTable.includes(language==='tr'
            ? 'kesinleşmedi' : 'provisional'));
        const confirmedCounts=run(`buildRfMonitorTable({Phases:[],
            FaultCountsSinceStartup:{Permanent:1,Temporary:2,Uncertain:0,
                Pending:0,IsFinal:true}})`);
        assert.ok(confirmedCounts.includes(language==='tr'
            ? 'bu RTU oturumu, kesin' : '(confirmed)'));
        const pendingCounts=run(`buildRfMonitorTable({Phases:[],
            FaultCountsSinceStartup:{Permanent:1,Temporary:2,Uncertain:0,
                Pending:2,IsFinal:false}})`);
        assert.ok(pendingCounts.includes(language==='tr'
            ? 'kapanış bekleyen 2' : 'awaiting closure 2'));
        assert.ok(pendingCounts.includes(language==='tr'
            ? 'kesinleşmedi' : 'provisional'));
        const maintenance=run(`buildRfMonitorTable({Phases:[
            {HasData:true,Online:true,Live:{Flags:3,FsmError:true}}]})`);
        assert.ok(maintenance.includes(language==='tr'
            ? 'Bakım gerekli' : 'Maintenance required'));
        assert.ok(maintenance.includes(`<td>${energyLabel}</td><td>${run("t('present')")}</td>`));
        const service=run(`buildRfMonitorTable({Phases:[],Maintenance:{
            SourceMismatches:2,StoreResetReason:3,CounterStatus:4,
            EpochFeeder:1,EpochPhases:7,EpochDurationMs:19600}})`);
        assert.ok(service.includes(language==='tr'?'servis silmesi':'service clear'));
        for(const [reason,tr,en] of [[1,'biçimlendirme','formatting'],[2,'durum kaybı','state loss']]){
            const reset=run(`buildRfMonitorTable({Phases:[],Maintenance:{StoreResetReason:${reason}}})`);
            assert.ok(reset.includes(language==='tr'?tr:en));
        }
        assert.ok(service.includes(language==='tr'?'ağ anahtarının':'network key provisioning'));
        assert.doesNotMatch(service, /bolatex/i);
        assert.ok(!service.includes('143/4'));
        const replayStorage=run(`buildRfMonitorTable({Phases:[],Maintenance:{ReplayStoragePhases:1}})`);
        assert.ok(replayStorage.includes(language==='tr'?'tekrar koruması belleği':'replay protection storage'));
        assert.ok(replayStorage.includes('F1/L1'));
        assert.ok(!service.includes('19600 ms'));
        assert.ok(!service.includes(language==='tr'?'doğrulanamayan 2':'2 events'));
        for(const unavailable of ['Online:false','Online:true,UptimeStalled:true']){
            const stale=run(`buildRfMonitorTable({Phases:[
                {HasData:true,${unavailable},Live:{Irms:9.75,Temp:300}}]})`);
            assert.ok(!stale.includes('9.750'));
            assert.ok(!stale.includes('<td>300'));
        }
        assert.ok(rfMonitor.includes(language === 'tr'
              ? 'Açma kondansatörü' : 'Trip capacitor'));
        const applied = run(`buildRfGroupStatus({State:'applied',Line:1,
            GroupId:7,MatchesDesired:true,HasReport:false})`);
        assert.ok(applied.includes(language === 'tr'
            ? 'Uygulandı ve CRC doğrulandı' : 'Applied and CRC verified'));
        const changed = run(`buildRfGroupStatus({State:'applied',Line:1,
            GroupId:7,MatchesDesired:false,HasReport:false})`);
        assert.ok(changed.includes(language === 'tr'
            ? 'İstenen ayarlar daha sonra değişti' : 'desired settings have changed'));
          const missingPower = run(`renderBoard({BatterySOC:null,
              BatterySOH:null,BatteryTemp:null,ChargePertance:null,
              ChargeState:null,HeaterState:null,HeaterPower:null})`);
          assert.ok(!missingPower.includes('NaN'));
          assert.ok(!missingPower.includes('0.0 %'));
          assert.equal(run('formatChargePhase(2)'), language === 'tr'
              ? 'Sabit akım' : 'Constant current');
          const powerRows = run(`renderBoard({DcVoltaji:12500,
              GirisAkimi:420,GirisGucu:865,AkuGucu:-120,Kaynak:1,
              TelemetriYasi:3,AlarmMaskesi:0x00089001,
              KartDurum:0x27,KartDurum2:0xD8})`);
          assert.ok(powerRows.includes('12500'));
          assert.ok(powerRows.includes('420'));
          assert.ok(powerRows.includes('86.5'));
          assert.ok(powerRows.includes('-12.0'));
          assert.ok(powerRows.includes(language === 'tr'
              ? 'PV (güneş)' : 'PV (solar)'));
          for (const name of language === 'tr'
              ? ['Akü seviyesi kritik düzeyde düşük', 'Ölçüm güncel değil',
                 'Şarj denetleyicisi okunamıyor', 'Kart komutlara kapalı']
              : ['Battery critically low', 'Measurement stale',
                 'Charger unreadable', 'Board not accepting commands']) {
            assert.ok(powerRows.includes(name), name);
          }
          assert.ok(powerRows.includes(language === 'tr'
              ? '4 etkin — 0x00089001' : '4 active — 0x00089001'));
          assert.ok(powerRows.includes('>3 s<'));
          const life = run(`renderBoard({PowerValidFields:1,TelemetriYasi:0,
              BatteryEquivalentCycles:0,BatteryRemainingCycles:2500,BatteryRemainingYearsX10:120})`);
          assert.ok(life.includes('>0<'));
          assert.ok(life.includes('>2500<'));
          assert.ok(life.includes(language === 'tr' ? '>12.0 yıl<' : '>12.0 years<'));
          const unknownLife = run(`renderBoard({PowerValidFields:1,TelemetriYasi:0,
              BatteryEquivalentCycles:65535,BatteryRemainingCycles:65535,BatteryRemainingYearsX10:120})`);
          assert.ok(!unknownLife.includes('65535'));
          assert.ok(unknownLife.includes(language === 'tr' ? '>12.0 yıl<' : '>12.0 years<'));
          const expiredLife = run(`renderBoard({PowerValidFields:1,TelemetriYasi:0,
              BatteryEquivalentCycles:65534,BatteryRemainingCycles:0,BatteryRemainingYearsX10:0})`);
          assert.ok(expiredLife.includes('>65534<'));
          assert.ok(expiredLife.includes(language === 'tr' ? '0,1 yıldan az' : 'Less than 0.1 year'));
          const staleLife = run(`renderBoard({PowerValidFields:1,TelemetriYasi:31,
              BatteryEquivalentCycles:9,BatteryRemainingCycles:2491,BatteryRemainingYearsX10:119})`);
          assert.ok(staleLife.includes('vstale'));
          const invalidLife = run(`renderBoardRow({PowerValidFields:0,BatteryRemainingCycles:2491},
              ['BatteryRemainingCycles','cycles',''],{stale:false})`);
          assert.ok(invalidLife.includes('vinv'));
          const powerNulls = run(`renderBoard({DcVoltaji:null,
              GirisAkimi:null,GirisGucu:null,AkuGucu:null,Kaynak:null,
              TelemetriYasi:null,AlarmMaskesi:null,KartDurum:null,
              KartDurum2:null})`);
          assert.ok(powerNulls.includes('>-<'));
          assert.ok(!powerNulls.includes('NaN'));
          /* Measurement summary must list exactly the missing families:
           * voltages(2) currents(4+16384) power(8) SOC(32+16384)
           * SOH(128) temperatures(256+512, BOTH required) charge(1024)
           * capacity(2048) source(4096). */
          {
            const full = 2|4|8|32|128|256|512|1024|2048|4096|16384;
            /* Poke ONE bit at a time; bit 14 (discharge) is shared by
             * the currents and SOC families, so its absence lists both. */
            const groups = language === 'tr'
              ? [[2,'gerilimler'],[4,'akımlar'],[8,'güç'],[32,'SOC'],
                 [128,'SOH'],[256,'sıcaklıklar'],[512,'sıcaklıklar'],
                 [1024,'şarj fazı'],[2048,'kapasite'],[4096,'kaynak'],
                 [16384,'akımlar, SOC']]
              : [[2,'voltages'],[4,'currents'],[8,'power'],[32,'SOC'],
                 [128,'SOH'],[256,'temperatures'],[512,'temperatures'],
                 [1024,'charge phase'],[2048,'capacity'],[4096,'source'],
                 [16384,'currents, SOC']];
            const ok = language === 'tr'
              ? 'Tüm ölçümler geçerli' : 'All measurements valid';
            const all = run(`renderBoard({PowerValidFields:${full}})`);
            assert.ok(all.includes(ok), 'full mask summary');
            const invalidWord = language === 'tr' ? 'Geçersiz:' : 'Invalid:';
            for (const [bit, label] of groups) {
              const html = run(`renderBoard({PowerValidFields:${full & ~bit}})`);
              /* The summary line must list exactly this one family. */
              assert.ok(html.includes(`${invalidWord} ${label}<`),
                  `${label} as the only listed group`);
            }
            /* One temperature bit alone is NOT enough (bit8 without bit9). */
            const half = run(`renderBoard({PowerValidFields:${full & ~512}})`);
            assert.ok(half.includes(`${invalidWord} `
                + (language === 'tr' ? 'sıcaklıklar' : 'temperatures') + '<'),
                'both temp bits required');
          }
          assert.equal(run('formatAlarmMask(0)'),
              language === 'tr' ? 'Alarm yok' : 'No alarms');
          assert.ok(powerRows.includes(language === 'tr'
              ? 'Şarj denetleyicisi güncel değil' : 'Charger data stale'));
          assert.ok(powerRows.includes(language === 'tr'
              ? 'MH ile kart bağlantısı: devre dışı' : 'MH link: disabled'));
          assert.ok(powerRows.includes(language === 'tr'
              ? 'Ayar kaynağı: servis' : 'Setting source: service'));
          assert.ok(powerRows.includes(language === 'tr'
              ? 'Sistem gücü ölçümü: hazırlanıyor'
              : 'System power measurement: initializing'));
          assert.ok(powerRows.includes(language === 'tr'
              ? 'Kart ölçümü güncel değil' : 'Board measurement stale'));
          assert.ok(powerRows.includes(language === 'tr'
              ? 'Ayar doğrulaması: reddedildi' : 'Setting verification: rejected'));
          for (let csq = 0; csq <= 31; csq++) {
            const board = run(`renderBoard({GsmSig: ${csq}})`);
            assert.ok(board.includes(run("t('fSignal')")));
            assert.ok(board.includes(`class="v">${csq}</span>`));
            assert.ok(!board.includes('dBm'));
        }
        for (const csq of ['99', '32', '-1', '1.5', 'null',
                           'undefined', 'NaN', '"13"']) {
            const board = run(`renderBoard({GsmSig: ${csq}})`);
            assert.ok(board.includes('class="v">' +
                      run("t('signalUnknown')") + '</span>'));
            assert.ok(!board.includes('dBm'));
        }
        assert.equal(run("t('signalUnknown')"),
                     language === 'tr' ? 'Bilinmiyor' : 'Unknown');
        for (const [kind, raw, expected, rating] of [
            ['rxlev', 0, '< -110 dBm', 'signalVeryWeak'],
            ['rxlev', 1, '-110 … < -109 dBm', 'signalVeryWeak'],
            ['rxlev', 16, '-95 … < -94 dBm', 'signalWeak'],
            ['rxlev', 26, '-85 … < -84 dBm', 'signalMid'],
            ['rxlev', 36, '-75 … < -74 dBm', 'signalStrong'],
            ['rxlev', 51, '-60 … < -59 dBm', 'signalExcellent'],
            ['rxlev', 63, '≥ -48 dBm', 'signalExcellent'],
            ['rscp', 0, '< -120 dBm', 'signalVeryWeak'],
            ['rscp', 96, '≥ -25 dBm', 'signalExcellent'],
            ['rsrp', 0, '< -140 dBm', 'signalVeryWeak'],
            ['rsrp', 1, '-140 … < -139 dBm', 'signalVeryWeak'],
            ['rsrp', 31, '-110 … < -109 dBm', 'signalWeak'],
            ['rsrp', 41, '-100 … < -99 dBm', 'signalMid'],
            ['rsrp', 51, '-90 … < -89 dBm', 'signalStrong'],
            ['rsrp', 61, '-80 … < -79 dBm', 'signalExcellent'],
            ['rsrp', 97, '≥ -44 dBm', 'signalExcellent'],
            ['rsrq', 0, '< -19.5 dB', 'signalVeryWeak'],
            ['rsrq', 1, '-19.5 … < -19 dB', 'signalWeak'],
            ['rsrq', 4, '-18 … < -17.5 dB', 'signalMid'],
            ['rsrq', 10, '-15 … < -14.5 dB', 'signalStrong'],
            ['rsrq', 20, '-10 … < -9.5 dB', 'signalExcellent'],
            ['rsrq', 34, '≥ -3 dB', 'signalExcellent']
        ]) {
            assert.equal(run(`formatSignal(${raw}, '${kind}')`),
                         expected + ' — ' + run(`t('${rating}')`));
        }
        for (const [kind, max] of [['rxlev', 63], ['rscp', 96],
                                   ['rsrp', 97], ['rsrq', 34]]) {
            for (const raw of ['99', '255', '-1', 'null', 'undefined',
                               'NaN', '1.5', String(max + 1)]) {
                assert.equal(run(`formatSignal(${raw}, '${kind}')`),
                             run("t('signalUnknown')"));
            }
        }
        for (const rat of [2, 3, 4]) {
            const key = rat === 4 ? 'GsmCEREG' : 'GsmCGREG';
            for (const reg of [1, 5]) {
                const board = run(`renderBoard({GsmRAT:${rat},${key}:${reg},
                    GsmRxlev:51,GsmRsrp:41,GsmRsrq:20})`);
                assert.ok(board.includes(`${rat}G /`));
                assert.ok(board.includes(run(reg===5?"t('networkRoaming')":"t('networkHome')")));
                assert.ok(board.includes('2G RSSI'));
                assert.ok(board.includes('4G RSRP'));
                assert.ok(board.includes('4G RSRQ'));
                assert.ok(board.includes('-60 … &lt; -59 dBm'));
                assert.ok(board.includes('-100 … &lt; -99 dBm'));
            }
        }
        for (const reg of [0, 2, 3]) {
            assert.ok(run(`formatNetwork({GsmRAT:4,GsmCEREG:${reg},
                           GsmCREG:1,GsmCGREG:5})`)
                      .endsWith(run("t('networkNotRegistered')")));
        }
        for (const reg of ['4', 'undefined', '99']) {
            assert.ok(run(`formatNetwork({GsmRAT:4,GsmCEREG:${reg}})`)
                      .endsWith(run("t('signalUnknown')")));
        }
        assert.equal(run('formatNetwork({GsmRAT:0,GsmCEREG:1})'),
                     run("t('signalUnknown')"));


        for(const [reg,label] of [[0,'networkNotRegistered'],[2,'networkSearch'],[3,'networkDenied'],[4,'signalUnknown']]){
            const mobile=run(`renderMobileNetwork({GsmRAT:4,GsmCEREG:${reg},GsmRsrp:41,GsmRsrq:20})`);
            assert.ok(mobile.includes(run(`t('${label}')`)));
            const visible=mobile.split('<details')[0];
            assert.ok(visible.includes('4G RSRP'));
            assert.ok(visible.includes('4G RSRQ'));
            assert.ok(!visible.includes('2G RSSI'));
            assert.ok(!visible.includes('3G RSCP'));
            assert.ok(!visible.includes('(CSQ)'));
        }
        for(const rat of [2,3,4]){
            const mobile=run(`renderMobileNetwork({GsmRAT:${rat}})`);
            const visible=mobile.split('<details')[0];
            assert.ok(visible.includes(run("t('signalUnknown')")));
            assert.ok(!visible.includes('good"'), 'signal alone never proves registration');
        }
        for(const age of [0,30,31,255,null]){
            const board=run(`renderBoard({TelemetriYasi:${age},PowerValidFields:32767,KartDurum:3,AlarmMaskesi:0})`);
            const panel=board.split('id="power-board"')[1];
            const head=panel.split('</div>')[0];
            const key=age===null||age===255?'powerUnavailable':age>30?'powerOld':'powerCurrent';
            assert.ok(head.includes(run(`t('${key}')`)));
        }
        const invalidPower=run('renderBoard({TelemetriYasi:2,PowerValidFields:0,KartDurum:3,KartDurum2:0,AlarmMaskesi:0})');
        const invalidPanel=invalidPower.split('id="power-board"')[1].split('<details')[0];
        assert.ok(invalidPanel.includes(run("t('powerUnavailable')")));
        assert.ok(invalidPanel.includes(run("t('powerAlarmUnknown')")));
        assert.ok(!invalidPanel.includes(run("t('alarmNone')")));
        assert.ok(!invalidPanel.includes('undefined'));
        const reserved=run('renderBoard({KartDurum:48,KartDurum2:255})');
        assert.ok(!reserved.includes('undefined'), 'reserved link mode must be unknown');
        for(const dip of [[0,0],[1,0],[0,1],[1,1],[null,undefined],[2,99]]){
            context.dip=dip;
            const io=run('renderDigitalIO({DIN:[1,0,1,0],RLY:[0,1],DIP:dip})');
            dip.forEach((value,index)=>{
                assert.ok(io.includes('SW'+(index+1)+' · '+
                    (value===1?'ON':value===0?'OFF':run("t('signalUnknown')"))));
            });
            assert.ok(io.includes('DIN1 · ON'));
            assert.ok(io.includes('RLY1 · OFF'));
        }
        const untouched={TelemetriYasi:255,BatteryTemp:-1000,BatterySOH:2550};
        context.untouched=untouched;run('renderBoard(untouched)');
        assert.deepEqual(untouched,{TelemetriYasi:255,BatteryTemp:-1000,BatterySOH:2550});
        for (const page of ['iec104', 'modbus', 'rf', 'board', 'device']) {
            run(`pageCache['${page}'] = {}; switchPageNow('${page}');`);
            assert.ok(body().length > 0, page + ' should render loaded data');
            run(`delete pageCache['${page}'];`);
        }
        for (const data of [{}, {L1T: 'temporary'}, {L2P: 'permanent'},
                            {L1T: 'temporary', L1P: 'permanent'}]) {
            run(`rfFaultCache[0] = ${JSON.stringify(data)}; faultFeeder = 0;`);
            for (const item of menu) {
                run(`switchPageNow('${item.dataset.id}');`);
                run("switchPage('iec-faults');");
                assert.equal(run('curId'), 'iec-faults');
                assert.ok(body().includes('id="faultContent"'));
                assert.equal(document.getElementById('title').textContent,
                             run("t('mFaults')"));
            }
        }
        run('selectFaultFeeder(1);');
        assert.ok(body().includes(run("t('faultsPress')")));
        run('selectFaultFeeder(0);');
        assert.ok(body().includes('temporary'));
    }
    run("switchPageNow('board');");
    const previousBody = body();
    const previousTitle = document.getElementById('title').textContent;
    run("const savedBuildFaults = buildFaults; buildFaults = () => {throw new Error('render failure')};");
    assert.throws(() => run("switchPage('iec-faults');"), /render failure/);
    assert.equal(run('curId'), 'board');
    assert.equal(body(), previousBody);
    assert.equal(document.getElementById('title').textContent, previousTitle);
    assert.ok(menu.find(item => item.dataset.id === 'board').classList.contains('a'));
    run('buildFaults = savedBuildFaults;');
    run("switchPage('iec-faults');");
    await run('loadFaults()');
    {
        assert.equal(run('loading'), false);
        assert.ok(body().includes(run("t('noRecords')")));
        assert.ok(!notices.some(item => item.className === 'toast err'));
    }
    const fields = {
        WebArayuzuPortu: 8080, SimKartPin: 1234, NtpServerPortu: 123,
        TimeZone: 3, PeriyodikModemResetPeriyodu: 12,
        WebIlkVeriZamanAsimi: 30, WebBostaKalmaZamanAsimi: 60,
        IEC104IlkVeriZamanAsimi: 30, IEC104BostaKalmaZamanAsimi: 60
    };
    for (const [key, value] of Object.entries(fields)) {
        const input = document.getElementById('dev-' + key);
        input.type = 'number';
        input.value = String(value);
    }
    document.getElementById('dev-SimKartPin').value='12';
    assert.equal(run("validatePage('device')"),false,'PIN matches existing backend constraints');
    document.getElementById('dev-SimKartPin').value='0';
    assert.equal(run("validatePage('device')"),true);
    document.getElementById('dev-SimKartPin').value='1234';
    document.getElementById('dev-SimKartAPN').value = 'new-apn';
    run("pageCache.device = {SeriNumarasi: 'SERIAL-123', SimKartAPN: 'old-apn', PeriyodikModemResetPeriyodu: 3600};");
    let request;
    context.fetch = async (url, options) => {
        if(!options.body)return {ok:true,status:200,json:async()=>({SaveBlocked:false})};
        request = {url, data: JSON.parse(options.body)};
        return {ok: true, status: 200, json: async () => ({success: true})};
    };
    await run("savePage('device')");
    assert.equal(request.url, '/config/device');
    assert.equal(request.data.PeriyodikModemResetPeriyodu, 43200);
    assert.equal(run('pageCache.device.SimKartAPN'), 'new-apn');
    assert.equal(run('pageCache.device.SeriNumarasi'), 'SERIAL-123');
    run("switchPageNow('board'); switchPage('device');");
    assert.ok(body().includes('value="new-apn"'));
    assert.match(body(), /id="dev-PeriyodikModemResetPeriyodu"[^>]*value="12"/);
    const savedCache = run('JSON.stringify(pageCache.device)');
    document.getElementById('dev-SimKartAPN').value = 'rejected-apn';
    for (const response of [
        {ok: true, status: 200, json: async () => ({success: false, error: 'rejected'})},
        {ok: false, status: 500}
    ]) {
        context.fetch = async () => response;
        await run("savePage('device')");
        assert.equal(run('JSON.stringify(pageCache.device)'), savedCache);
        assert.equal(run('loading'), false);
    }
    const configFields = {
        'iec-Port': 2404, 'iec-PeriodicSend': 60, 'iec-T0': 30,
        'iec-T1': 45, 'iec-T2': 30, 'iec-T3': 30, 'iec-K': 64,
        'iec-W': 24, 'iec-OriginatorAddr': 1, 'iec-CommonAddr': 1,
        'iec-SBOTimeout': 30, 'iec-AkuUyarisi': 10000,
        'iec-ModemReset': 10001, 'iec-Relay1IOA': 10002, 'iec-Relay2IOA': 10003,
        'iec-DIN1IOA': 10004, 'iec-DIN2IOA': 10005, 'iec-DIN3IOA': 10006,
        'iec-DIN4IOA': 10007, 'mod-CihazID': 1, 'mod-BaudRate': 115200
    };
    for (const [id, value] of Object.entries(configFields)) {
        const input = document.getElementById(id);
        input.type = 'number';
        input.value = String(value);
    }
    assert.match(run("renderIec104({Hatlar:{}})"), /data-key="TemporaryFaultBase"/);
    assert.match(run("renderIec104({Hatlar:{}})"), /data-key="PermanentFaultBase"/);
    for (const [value, valid] of [[19,false],[20,true],[60,true],
                                  [255,true],[256,true],[65525,true],
                                  [65526,false],[65535,false],[20.5,false]]) {
        document.getElementById('iec-T3').value = String(value);
        assert.equal(run("validatePage('iec104')"), valid, 'T3='+value);
    }
    document.getElementById('iec-T3').value = '60';
    document.getElementById('iec-T2').value = '45';
    assert.equal(run("validatePage('iec104')"), false, 'T2 equals T1');
    document.getElementById('iec-T2').value = '46';
    assert.equal(run("validatePage('iec104')"), false, 'T2 exceeds T1');
    document.getElementById('iec-T1').value = '2';
    document.getElementById('iec-T2').value = '1';
    document.getElementById('iec-T0').value = '1';
    assert.equal(run("validatePage('iec104')"), true, 'small valid timeouts');
    document.getElementById('iec-T1').value = '45';
    document.getElementById('iec-T2').value = '30';
    document.getElementById('iec-T0').value = '90';
    const sbo = document.getElementById('iec-SBO');
    sbo.type = 'checkbox';
    sbo.checked = true;
    run('updateSboRange()');
    assert.equal(document.getElementById('iec-SBOTimeout').max,'300');
    document.getElementById('iec-OriginatorAddr').value = '0';
    document.getElementById('iec-CommonAddr').value = '300';
    assert.equal(run("validatePage('iec104')"), true);
    document.getElementById('iec-OriginatorAddr').value = '256';
    assert.equal(run("validatePage('iec104')"), false);
    document.getElementById('iec-OriginatorAddr').value = '255';
    document.getElementById('iec-CommonAddr').value = '65534';
    assert.equal(run("validatePage('iec104')"), true);
    document.getElementById('iec-CommonAddr').value = '65535';
    assert.equal(run("validatePage('iec104')"), false);
    document.getElementById('iec-CommonAddr').value = '65536';
    assert.equal(run("validatePage('iec104')"), false);
    document.getElementById('iec-CommonAddr').value = '300';
    document.getElementById('iec-SBOTimeout').value = '301';
    assert.equal(run("validatePage('iec104')"), false);
    sbo.checked = false;
    run('updateSboRange()');
    assert.equal(document.getElementById('iec-SBOTimeout').max,'65535');
    document.getElementById('iec-SBOTimeout').value = '65535';
    assert.equal(run("validatePage('iec104')"), true);
    document.getElementById('iec-SBOTimeout').value = '65536';
    assert.equal(run("validatePage('iec104')"), false);
    sbo.checked = true;
    document.getElementById('iec-SBOTimeout').value = '30';
    context.fetch = async (url, options) => {
        if(!options.body)return {ok:true,status:200,json:async()=>({SaveBlocked:false})};
        request = {url, data: JSON.parse(options.body)};
        return {ok: true, status: 200, json: async () => ({success: true})};
    };
    for (const page of ['iec104', 'modbus', 'rf']) {
        run(`pageCache['${page}'] = {};`);
        await run(`savePage('${page}')`);
        if(page==='rf')await document.getElementById('okConfirm').onclick();
        assert.equal(request.url, '/config/' + page);
        assert.deepEqual(JSON.parse(run(`JSON.stringify(pageCache['${page}'])`)), request.data);
    }
    for (const interval of [0, 1, 86400]) {
        document.getElementById('iec-PeriodicSend').value = String(interval);
        await run("savePage('iec104')");
        assert.equal(request.url, '/config/iec104');
        assert.equal(request.data.PeriodicSend, interval);
        assert.equal(run('pageCache.iec104.PeriodicSend'), interval);
    }
    const ioaError = 'IOA overlap: Hatlar.IOA_R_AnlikAkim[1] (feeder 2) and Hatlar.TemporaryFaultBase[0] (feeder 1)';
    const iecCache = run('JSON.stringify(pageCache.iec104)');
    context.fetch = async () => ({ok: false, status: 400, text: async () => ioaError});
    await run("savePage('iec104')");
    assert.ok(notices.some(item => item.className === 'toast err' && item.textContent.includes(ioaError)));
    assert.equal(run('JSON.stringify(pageCache.iec104)'), iecCache);
    assert.equal(run('loading'), false);
    // Real Save path: a collision must mark both fields and make no POST.
    // (Modbus address inputs were removed with the fixed register map; the
    // collision coverage now applies to the IEC104 IOA page only.)
    const originalQuery = document.querySelector;
    const originalQueryAll = document.querySelectorAll;
    for (const page of ['iec104']) {
        const prefix = page === 'iec104' ? 'iec' : 'mod';
        const makeField = (key, index, value, label) => {
            const input = element(), error = element(), hint = element();
            input.type = 'number'; input.value = String(value);
            input.dataset = {id: prefix, key, i: String(index)};
            input.closest = () => ({querySelector: selector => selector === '.err' ? error : selector === '.register-info' ? hint : {textContent: label}});
            input.error = error; input.hint = hint;
            return input;
        };
        const keyPrefix = page === 'iec104' ? 'IOA' : 'ADDR';
        const a = makeField(keyPrefix + '_R_AnlikAkim', 0, 100, 'Fault current');
        const b = makeField(keyPrefix + '_S_AnlikAkim', 0, 100, 'Fault current');
        const c = makeField(keyPrefix + '_R_AnlikAkim', 1, 200, 'Fault current');
        const active = [element(), element()];
        active.forEach((input, index) => {
            input.type = 'checkbox'; input.checked = true;
            input.dataset = {id: prefix, key: 'inUse', i: String(index)};
        });
        const fields = [a, b, c];
        let fault;
        if (page === 'iec104') {
            fault = makeField('TemporaryFaultBase', 0, 100000, 'Temporary fault');
            fields.push(fault);
        }
        document.querySelectorAll = selector => {
            if (!selector.includes('[data-id="' + prefix + '"]')) return originalQueryAll(selector);
            const index = selector.match(/data-i="(\d+)"/);
            return (selector.includes(':not') ? fields : [...active, ...fields])
                .filter(input => !index || input.dataset.i === index[1]);
        };
        document.querySelector = selector => {
            const index = selector.match(/data-i="(\d+)"/);
            const key = selector.match(/data-key="([^"]+)"/);
            return [...active, ...fields].find(input => index && key && input.dataset.i === index[1] && input.dataset.key === key[1]) || null;
        };
        run(`pageCache['${page}'] = {};`);
        let posts = 0;
        context.fetch = async () => { posts++; return {ok: true, status: 200, json: async () => ({success: true})}; };
        await run(`savePage('${page}')`);
        assert.equal(posts, 0, page + ' duplicate address must block POST');
        assert.equal(a.classList.contains('invalid'), true);
        assert.equal(b.classList.contains('invalid'), true);
        assert.ok(a.error.textContent.includes('L2'));
        assert.ok(b.error.textContent.includes('L1'));
        const rendered = run(page === 'iec104' ? 'renderIec104({Hatlar:{}})' : 'renderModbus({Hat:{}})');
        const allKeys = [...new Set([...rendered.matchAll(/data-id="(?:iec|mod)" data-key="([^"]+)" data-i="0"/g)]
            .map(match => match[1]).filter(key => key !== 'inUse'))];
          assert.equal(allKeys.length, page === 'iec104' ? 17 : 12);
        const originalKey = b.dataset.key;
        // Every actual rendered address field must collide across categories.
        a.value = '1000';
        for (const key of allKeys) {
            b.dataset.key = key;
            b.value = '1000';
            await run(`savePage('${page}')`);
            assert.equal(posts, 0, page + ': ' + key + ' must block POST');
            assert.equal(a.classList.contains('invalid'), true, key);
            assert.equal(b.classList.contains('invalid'), true, key);
            // Also exercise each field on another feeder.
            b.dataset.i = '1';
            b.value = /FaultBase$/.test(key) ? '820' : '1000';
            await run(`savePage('${page}')`);
            assert.equal(posts, 0, page + ': cross-feeder ' + key);
            assert.equal(b.classList.contains('invalid'), true, key);
            b.dataset.i = '0';
        }
        b.dataset.key = originalKey;
        if (page === 'modbus') {
            a.value = '49499';
            b.value = '200';
            c.value = '300';
            await run("savePage('modbus')");
            assert.equal(posts, 0, 'FLOAT32 crossing RF quality must block POST');
            assert.ok(a.error.textContent.includes('49500'));
            assert.equal(a.classList.contains('invalid'), true);
        }
        a.value = '100';
        b.value = '102';
        if (page === 'modbus') {
            assert.ok(rendered.includes('oninput="updateModbusRegisterHint(this)"'));
            for (const key of allKeys) {
                context.hintField = a;
                a.dataset.key = key;
                a.value = '40001';
                run('updateModbusRegisterHint(hintField)');
                const isFloat = /_(AnlikAkim|AnlikAkim)$/.test(key);
                assert.equal(a.hint.textContent, isFloat ?
                    'FLOAT32 · 2 register · 40001–40002' :
                    'UINT16 · 1 register · 40001', key);
                assert.ok(run(`feederField('mod', '${key}', 0, 'Address', 40001)`)
                    .includes(a.hint.textContent), 'initial hint: ' + key);
            }
            a.dataset.key = keyPrefix + '_R_AnlikAkim';
            a.value = '40003';
            run('updateModbusRegisterHint(hintField)');
            assert.equal(a.hint.textContent, 'FLOAT32 · 2 register · 40003–40004');
            a.value = '';
            run('updateModbusRegisterHint(hintField)');
            assert.equal(a.hint.textContent, 'FLOAT32 · 2 register · —');
            a.value = '40001'; b.value = '40002';
            await run("savePage('modbus')");
            assert.equal(posts, 0, '40001/40002 overlap must block POST');
            assert.ok(a.error.textContent.includes('40002'));
            assert.ok(a.error.textContent.includes('L2'));
            assert.ok(b.error.textContent.includes('40002'));
            assert.ok(b.error.textContent.includes('L1'));
            a.value = '100';
            b.value = '101';
            await run("savePage('modbus')");
            assert.equal(posts, 0, 'FLOAT32 low word overlap must block POST');
            b.value = '102';
        }
        c.value = '100';
        await run(`savePage('${page}')`);
        assert.equal(posts, 0, 'cross-feeder duplicate must block POST');
        active[1].checked = false;
        await run(`savePage('${page}')`);
        assert.equal(posts, 1, 'inactive feeder must not block POST');
        active[1].checked = true;
        c.value = '200';
        if (page === 'iec104') {
            a.value = '100179';
            await run("savePage('iec104')");
            assert.equal(posts, 1, 'fault window collision must block POST');
            a.value = '100';
            context.fetch = async () => { posts++; return {ok: false, status: 400, text: async () => ioaError}; };
            await run("savePage('iec104')");
            assert.equal(c.classList.contains('invalid'), true);
            assert.equal(fault.classList.contains('invalid'), true);
            assert.ok(!c.error.textContent.includes('Hatlar.'));
            assert.ok(c.error.textContent.length > 0);
        } else {
            a.value = '65535';
            await run("savePage('modbus')");
            assert.equal(posts, 1, 'FLOAT32 range overflow must block POST');
            a.value = '100';
        }
        document.querySelector = originalQuery;
        document.querySelectorAll = originalQueryAll;
    }
    let rfPosts = 0;
    let rfWarning;
    const rfRequests = [];
    context.fetch = async (url, options = {}) => {
        rfRequests.push(url);
        if (options.method === 'POST') rfPosts++;
        return {ok: true, status: 200, json: async () => options.method === 'POST'
            ? {success: true, warning: rfWarning}
            : {State: 'idle', BatchState: 'idle', SaveBlocked: false}};
    };
    run("pageCache.rf={inUse:[true]};dirtyPages.rf=new Set();loading=false;curId='rf';");
    run("LNG='tr'");
    for(const [key,value] of Object.entries({HatID:1,ZoneID:1,
        SetEdilebilirAcmaArizaSayisi:3,OluHatAkimiDogrulamaSuresi:200,
        YenilenmeSifirlamaSuresi:30,SistemNominalAkimi:6,
        SetEdilebilirActirmaEsikAkimi:13,ArtimliAkimEsigi:1000,
        HatKopukHatBosta:2})){
        const input=document.getElementById('rf-'+key+'-0');
        input.type='number';
        input.value=String(value);
    }
    document.getElementById('rf-inUse-0').checked = true;
    for (const value of [1, 4]) {
        document.getElementById('rf-HatID-0').value = String(value);
        assert.equal(run("validatePage('rf')"), true);
    }
    for (const value of [0, 5, 6, 7]) {
        document.getElementById('rf-HatID-0').value = String(value);
        assert.equal(run("validatePage('rf')"), false,
            'active RF feeder must be in 1..4');
    }
    document.getElementById('rf-inUse-0').checked = false;
    document.getElementById('rf-HatID-0').value = '0';
    assert.equal(run("validatePage('rf')"), true,
        'an inactive row may remain unassigned');
    document.getElementById('rf-inUse-0').checked = true;
    document.getElementById('rf-HatID-0').value = '1';
    for (const value of [1, 2200]) {
        document.getElementById('rf-ArtimliAkimEsigi-0').value = String(value);
        assert.equal(run("validatePage('rf')"), true);
    }
    document.getElementById('rf-ArtimliAkimEsigi-0').value = '2200.1';
    assert.equal(run("validatePage('rf')"), false);
    document.getElementById('rf-ArtimliAkimEsigi-0').value = '1000';
    document.getElementById('rf-SistemNominalAkimi-0').value = '2';
    document.getElementById('rf-SetEdilebilirActirmaEsikAkimi-0').value = '2.4';
    assert.equal(run("validatePage('rf')"), false);
    document.getElementById('rf-SetEdilebilirActirmaEsikAkimi-0').value = '5';
    assert.equal(run("validatePage('rf')"), true);
    document.getElementById('rf-SistemNominalAkimi-0').value = '200';
    document.getElementById('rf-SetEdilebilirActirmaEsikAkimi-0').value = '240';
    assert.equal(run("validatePage('rf')"), true);
    document.getElementById('rf-SistemNominalAkimi-0').value = '6';
    document.getElementById('rf-SetEdilebilirActirmaEsikAkimi-0').value = '13';
    await run("savePage('rf')");
    assert.equal(rfPosts, 0, 'confirmation must precede save');
    assert.ok(notices.at(-1).innerHTML.includes('Satır 1'));
    document.getElementById('cancelConfirm').onclick();
    assert.equal(rfPosts, 0, 'cancel must not save');
    await run("savePage('rf')");
    await document.getElementById('okConfirm').onclick();
    assert.equal(rfPosts, 1);
    assert.ok(rfRequests.includes('/config/rf'));
    assert.ok(!rfRequests.some(url => url.includes('/config/rf/apply/')));
    assert.ok(rfRequests.includes('/status/rf-group'));
    rfWarning = 'backup_failed';
    await run("savePageData('rf',{inUse:[true]})");
    assert.ok(notices.at(-1).textContent.includes('yedek kopyaya yazılamadı'));
    rfWarning = undefined;
    const timedWait = run("buildRfGroupStatus({State:'idle',BatchState:'running',InventoryPending:true,WaitReason:'storage',WaitTotalMs:125000,WaitReasonMs:7000})");
    assert.ok(timedWait.includes('125 s'));
    assert.ok(timedWait.includes('7 s'));
    assert.ok(!timedWait.includes('rfWait_storage'));
    assert.equal(run("buildRfGroupStatus({State:'idle',BatchState:'running',InventoryPending:true,WaitReason:'storage',WaitTotalMs:125000,WaitReasonMs:7000})"),timedWait);
    const inventoryProgress = run("buildRfGroupStatus({State:'idle',BatchState:'running',InventoryPending:true})");
    assert.ok(inventoryProgress.includes('Eski kayıtlar boşaltılıp envanter güncelleniyor'));
    assert.equal(run("rfCanAbort({BatchState:'running',InventoryPending:true})"), false);
    const storageStopped = run("buildRfGroupStatus({State:'idle',BatchState:'stopped',StopReason:'storage'})");
    assert.ok(storageStopped.includes('RF uygulaması başlatılmadı'));
    const rfHtml = run('renderRf(pageCache.rf)');
    assert.match(rfHtml, /id="rf-HatID-0"[^>]*min="0"[^>]*max="4"/);
    assert.ok(!rfHtml.includes('rf-apply-group'));
    assert.ok(!rfHtml.includes('applyRfConfig()'));
    const progress = run("buildRfGroupStatus({State:'failed',BatchState:'stopped',Targets:7,Applied:1,BatchLine:2,GroupStarted:true})");
    assert.ok(progress.includes('Ayar gönderimi durdu'));
    assert.ok(progress.includes('Satır 1: Uygulandı'));
    assert.ok(progress.includes('Satır 2: Ayarlar cihazlarda uygulanamadı'));
    assert.ok(progress.includes('Satır 3: Uygulanmadı'));
    for (const language of ['tr', 'en']) {
        run(`LNG='${language}'`);
        const failedReport = {State:'failed',BatchState:'stopped',Targets:1,
            BatchLine:1,Line:1,Feeder:3,GroupStarted:true,HasReport:true,
            MHState:4,Reason:1,MemberBitmap:4,InventoryState:'ready'};
        context.failedReport = failedReport;
        const errorPanel = run('buildRfGroupStatus(failedReport)');
        const mainResult = errorPanel.split('<details>')[0];
        assert.ok(mainResult.includes(language==='tr'?'fider 3':'feeder 3'));
        assert.ok(mainResult.includes(language==='tr'?'canlı veri':'live data'));
        assert.ok(mainResult.includes(language==='tr'?'RF İzleme':'RF Monitoring'));
        assert.ok(mainResult.includes(run("tf('rfFailedMembers',{members:'3'})")));
        assert.ok(!mainResult.includes('L3'), 'bitmap must not invent a phase identity');
        for (const reason of [2,3,4,5,6,7,8,9,10,99]) {
            failedReport.Reason = reason;
            const result = run('buildRfGroupStatus(failedReport)').split('<details>')[0];
            assert.ok(result.includes(run("t('rfNextAction')")));
            assert.ok(!/rfReason_|rfAction/.test(result));
            if (reason===99) assert.ok(result.includes('99'));
        }
        failedReport.State='uncertain';
        const uncertain = run('buildRfGroupStatus(failedReport)');
        assert.ok(uncertain.includes(language==='tr'?'uygulanmış olabilir':'may have been applied'));
        failedReport.GroupStarted=false;
        assert.ok(!run('buildRfGroupStatus(failedReport)').includes('role="status"'),
            'a stale group report must not explain a group that never started');
    }
    run("LNG='tr'");
    const stopped = run("buildRfGroupStatus({State:'idle',BatchState:'stopped',Targets:1,BatchLine:1,GroupStarted:false,StopReason:'start_rejected'})");
    assert.ok(stopped.includes('Faz cihazı atamalarını'));
    const partial = run("buildRfGroupStatus({State:'failed',HasReport:true,MHState:4,Reason:6})");
    assert.ok(partial.includes('Ayarlar kısmen uygulandı'));
    assert.ok(partial.includes('Otomatik tekrar yapılmaz'));
    const badAdc = run('renderBoard({ADCValid:0,ADCSampleAgeMs:4294967295,"3V3":65535,"3V8":65535,"5V":65535,TDIE:-128})');
    assert.ok(!badAdc.includes('65535'), 'failed ADC rails must not appear as voltages');
    assert.ok(!badAdc.includes('4294967295'), 'unknown ADC age must not appear as real age');
    assert.ok(badAdc.includes('vinv'), 'ADC error must be visibly invalid');
    const goodAdc = run('renderBoard({ADCValid:1,ADCSampleAgeMs:12,"3V3":3300})');
    assert.ok(goodAdc.includes('3300') || goodAdc.includes('3.300') || goodAdc.includes('3,300'));
    assert.ok(goodAdc.includes('ADC örnek yaşı'), 'sample age must be visible');
    assert.ok(run("renderBoard({BatteryCapacityUnknown:1})").includes('Akü kapasitesi bilinmiyor'));
    assert.ok(!run("renderBoard({BatteryCapacityUnknown:null})").includes('Akü kapasitesi bilinmiyor'));
    context.fetch = async () => ({ok:true,status:200,json:async()=>({SaveBlocked:true,BatchState:'running'})});
    await run("savePage('rf')");
    assert.equal(rfPosts, 2, 'busy operation must not save');
    assert.equal(document.getElementById('save-rf').disabled, true);
    run('hideLoad()');
    assert.equal(document.getElementById('save-rf').disabled, true);
    context.fetch = async (url, options={}) => {
        if (options.method === 'POST') {rfPosts++;return {ok:false,status:500};}
        return {ok:true,status:200,json:async()=>({SaveBlocked:false,BatchState:'idle'})};
    };
    run("dirtyPages.rf.add('unsaved')");
    await run("savePage('rf')");
    await document.getElementById('okConfirm').onclick();
    assert.equal(run("hasDirty('rf')"), true, 'failed save must preserve edits');
    assert.equal(rfPosts, 3);
    // Opening RF and saving must not read application status automatically.
    let automaticStatusReads = 0;
    context.fetch = async url => {
        if (url === '/status/rf-group') automaticStatusReads++;
        return {ok:true,status:200,json:async()=>({success:true})};
    };
    run("renderPage('rf',pageCache.rf)");
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(automaticStatusReads,0,'opening RF must not refresh status');
    await run("savePageData('rf',{inUse:[true]})");
    assert.equal(automaticStatusReads,0,'save must leave status for manual refresh');
    // Clearing a device updates the draft and the normalized cache without GET.
    const removedEui = '1122334455667788';
    const rfInput = document.getElementById('rf-R_DEVICEID-0');
    rfInput.value = removedEui;
    rfInput.dataset.original = removedEui;
    rfInput.closest = () => null;
    run("clearRfEui(0,'R_DEVICEID')");
    assert.equal(rfInput.value, '');
    assert.equal(run("hasDirty('rf')"), true);
    const oldFetch = context.fetch;
    let draftReads = 0;
    context.fetch = async (url, options = {}) => {
        if (options.method !== 'POST') draftReads++;
        return {ok:true,status:200,json:async()=>({success:true})};
    };
    run(`pageCache.rf={root:{inUse:[true],HatID:[1],R_DEVICEID:['${removedEui}']}}`);
    await run("savePageData('rf',{inUse:[true],HatID:[1],R_DEVICEID:['']})");
    assert.equal(run('pageCache.rf.root.R_DEVICEID[0]'), '');
    run("renderPage('rf',pageCache.rf)");
    assert.ok(!body().includes(`value="${removedEui}"`));
    assert.equal(draftReads, 0, 'clear/save/render must not re-read settings');
    assert.equal(run("normalRfEui('0000000000000000')"), '');
    for (const language of ['tr', 'en']) {
        run(`LNG='${language}'`);
        const removal = run(`rfChangeSummary({inUse:[true],HatID:[1],R_DEVICEID:['${removedEui}']},{inUse:[true],HatID:[1],R_DEVICEID:['']})`);
        assert.ok(removal.includes(removedEui));
        const move = run(`rfChangeSummary({inUse:[true],HatID:[1],R_DEVICEID:['${removedEui}']},{inUse:[true],HatID:[2],S_DEVICEID:['${removedEui}']})`);
        assert.ok(move.includes(removedEui));
        assert.ok(move.includes('L1') && move.includes('L2'));
        const partial = run("buildRfGroupStatus({State:'idle',BatchState:'partial',Targets:1,Skipped:1,Applied:0,GroupStarted:false})");
        assert.ok(partial.includes(run("t('rfMembersMissing')")));
        assert.ok(!partial.includes('rfBatchPartial'));
    }
    run("LNG='tr'");
    context.fetch = oldFetch;
    // Status snapshots must not present an unrelated previous group as success.
    for (const language of ['tr', 'en']) {
        run(`LNG='${language}'`);
        const oldApplied = run("buildRfGroupStatus({State:'applied',Line:8,GroupId:255,MatchesDesired:false,BatchState:'running',InventoryPending:true,InventoryState:'loading',Targets:1,Applied:0,GroupStarted:false})");
        assert.ok(oldApplied.includes(run("t('rfStageSaved')")));
        assert.ok(oldApplied.includes(run("t('rfInventoryLoading')")));
        assert.ok(!oldApplied.includes(run("t('rfGroupChanged')")));
        assert.ok(!oldApplied.includes('255'));
        const completed = run("buildRfGroupStatus({State:'failed',BatchState:'complete',InventoryState:'ready',Targets:1,Applied:1,GroupStarted:false})");
        assert.ok(completed.includes(run("t('rfInventoryReady')")));
        assert.ok(!completed.includes(run("t('rfGroupFailed')")));
        const empty = run("buildRfGroupStatus({State:'idle',BatchState:'complete',InventoryState:'empty',Targets:0,Applied:0,GroupStarted:false})");
        assert.ok(empty.includes(run("t('rfInventoryEmpty')")));
        const recovered = run("buildRfGroupStatus({State:'idle',BatchState:'idle',InventoryRecoveryPending:true,InventoryState:'loading'})");
        assert.ok(recovered.includes(run("t('rfRecoveryPending')")));
        assert.ok(!recovered.includes(run("t('rfBatchComplete')")));
        const storage = run("buildRfGroupStatus({State:'applied',BatchState:'stopped',StopReason:'storage',InventoryState:'ready',GroupStarted:false})");
        assert.ok(storage.includes(run("t('rfInventoryNotStarted')")));
    }
    run("LNG='tr'");
    assert.equal(run("rfCanAbort({State:'waiting'})"), false);
    assert.equal(run("rfCanAbort({State:'waiting',CanAbort:false})"), false);
    assert.equal(run("rfCanAbort({State:'waiting',CanAbort:true})"), true);
    assert.equal(run("rfCanAbort({CanAbort:true,InventoryPending:true})"), false);
    // RF refresh must acknowledge a successful read even if state is unchanged.
    let abortPosts=0;
    context.fetch=async(url,options={})=>{
        if(options.method==='POST'){abortPosts++;return {ok:false,status:409,
            text:async()=> 'RF abort not started: check current group state'};}
        return {ok:true,status:200,json:async()=>({State:'idle',BatchState:'idle',SaveBlocked:false})};
    };
    scheduledTimers.length=0;
    await run('readRfGroupStatus(true)');
    assert.equal(run('loading'), false);
    assert.equal(document.getElementById('requestLoading').removed, true,
        'successful RF status reads must close the loading overlay');
    assert.ok(!scheduledTimers.some(timer=>timer.delay===5000),
        'manual refresh must not schedule another RF status read');
    assert.ok(document.getElementById('rf-status-read').textContent.includes(run("t('rfStatusUpdated')")),
        'successful refresh needs visible feedback');
    assert.equal(document.getElementById('rf-abort').disabled,true,
        'idle has no job to cancel');
    await run('abortRfConfig()');
    assert.equal(abortPosts,0,'idle cancel must not send POST');
    context.fetch=async(url,options={})=>{
        if(options.method==='POST'){abortPosts++;return {ok:false,status:409,
            text:async()=> 'RF abort not started: check current group state'};}
        return {ok:true,status:200,json:async()=>({State:'waiting',BatchState:'running',GroupStarted:true,SaveBlocked:true,CanAbort:true})};
    };
    await run('abortRfConfig()');
    assert.equal(abortPosts,1);
    assert.ok(notices.some(item=>item.textContent.includes('RF abort not started: check current group state')),
        '409 must preserve the server explanation');
    context.fetch=async()=>({ok:true,status:200,json:async()=>({State:'failed',BatchState:'stopped',GroupStarted:true,Targets:1,BatchLine:1,SaveBlocked:false,StopReason:'group_error'})});
    await run('readRfGroupStatus(true)');
    assert.ok(document.getElementById('rf-group-status').innerHTML.includes(run("t('rfBatchStopped')")));
    assert.equal(document.getElementById('rf-abort').disabled,true);
    assert.equal(document.getElementById('save-rf').disabled,false);

    const lastRfStatus=run('JSON.stringify(pageCache.rfGroup)');
    context.fetch=async()=>({ok:false,status:500});
    await run('readRfGroupStatus(true)');
    assert.equal(run('loading'), false);
    assert.equal(document.getElementById('requestLoading').removed, true,
        'failed RF status reads must close the loading overlay');
    assert.ok(document.getElementById('rf-status-read').textContent.includes('HTTP 500'));
    assert.equal(run('JSON.stringify(pageCache.rfGroup)'),lastRfStatus);
    assert.equal(document.getElementById('rf-status-refresh').disabled,false);
    run('hideLoad()');
    assert.equal(document.getElementById('rf-abort').disabled,true);

    let resolveStatus;
    context.fetch = async () => ({ok: true, status: 200,
        json: () => new Promise(resolve => {resolveStatus = resolve;})});
    const pendingStatus = run('readRfGroupStatus(true)');
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(run('loading'), true);
    const rfLoadingOverlay = document.getElementById('requestLoading');
    assert.equal(rfLoadingOverlay.className, 'loading');
    assert.ok(rfLoadingOverlay.innerHTML.includes('spinner'));
    assert.notEqual(rfLoadingOverlay.removed, true);
    assert.equal(await run('readRfGroupStatus(true)'), null,
        'a pending status read must not start a second request');
    run("pageCache.rf={inUse:[true]};invalidateRfGroupStatus()");
    resolveStatus({State: 'applied', MatchesDesired: true});
    await pendingStatus;
    assert.equal(run('loading'), false);
    assert.equal(rfLoadingOverlay.removed, true,
        'an invalidated RF response must also close its loading overlay');
    assert.equal(run('pageCache.rfGroup'), undefined,
        'a late status response for older desired settings must be ignored');
    assert.equal(document.getElementById('rf-status-refresh').disabled,false,
        'invalidated old reads must not leave refresh locked');
    // Exercise actual page actions: draft preservation, read confirmation,
    // accepted-save state and browser read timestamps.
    run("loading=false;pageCache.modbus={CihazID:37,BaudRate:19200};renderPage('modbus');");
    const oldBodyQuery=document.getElementById('body').querySelectorAll;
    const input=element();input.type='number';input.id='mod-CihazID';
    input.value='41';input.dataset.original='37';input.closest=()=>null;
    const bodyElement=document.getElementById('body');
    let renderedBody=bodyElement.innerHTML;
    bodyElement.querySelectorAll=selector=>selector==='[data-dirty]'?[input]:[];
    Object.defineProperty(bodyElement,'innerHTML',{configurable:true,
        get:()=>renderedBody,set:value=>{
            renderedBody=value;
            const match=value.match(/id="mod-CihazID"[^>]*value="([^"]*)"/);
            if(match)input.value=match[1];
        }});
    context.draftInput=input;
    run("dirtyPages.modbus=new Set([draftInput]);LNG='tr';setLang('en');");
    assert.equal(input.value,'41','language change preserves edited value');
    assert.equal(input.dataset.original,'37','original value remains the device value');
    assert.equal(run("hasDirty('modbus')"),true,'language change preserves dirty state');
    let readCalls=0;
    context.fetch=async()=>{readCalls++;return {ok:true,status:200,json:async()=>({CihazID:38,BaudRate:19200})};};
    await run("readPage('modbus')");
    assert.equal(readCalls,0,'read waits for explicit discard confirmation');
    document.getElementById('cancelConfirm').onclick();
    assert.equal(input.value,'41','cancelling read preserves edits');
    await run("readPage('modbus')");
    await document.getElementById('okConfirm').onclick();
    assert.equal(readCalls,1);
    assert.equal(run('pageCache.modbus.CihazID'),38);
    assert.equal(run("hasDirty('modbus')"),false);
    assert.ok(run("readStamp('modbus')").includes('UTC'));
    Object.defineProperty(bodyElement,'innerHTML',{configurable:true,writable:true,value:renderedBody});
    bodyElement.querySelectorAll=oldBodyQuery;
    await run("savePageData('modbus',{CihazID:38,BaudRate:19200})");
    assert.equal(document.getElementById('state-modbus').textContent,run("t('stSaved')"));
    context.fetch=async()=>({ok:false,status:500});
    await run("readPage('modbus')");
    assert.equal(document.getElementById('state-modbus').textContent,run("t('stSaved')"),'failed read must not invent a read result');
    const euiInput=document.getElementById('rf-R_DEVICEID-0');euiInput.dispatchEvent=()=>{};
    document.getElementById('rf-assign-f-0011223344556677').value='0';
    context.Event=class {constructor(type){this.type=type;}};
    run("rfAssignEui('0011223344556677','R')");
    assert.ok(notices.at(-1).textContent.includes('L1'));
    assert.ok(notices.at(-1).textContent.includes(run("t('tEuiAssigned')").split('{n}')[0]));
    assert.ok(!notices.at(-1).textContent.includes('phase R'));
    const consoleLines=[];context.consoleLines=consoleLines;
    run('const appendBeforeTest=trmAppend;trmAppend=text=>consoleLines.push(text)');
    document.getElementById('trmCmd').value='status';
    context.fetch=async()=>({ok:true,status:200,json:async()=>({pending:false})});
    await run('trmSend()');
    assert.equal(consoleLines.at(-1),run("t('commandUnknown')"));
    assert.equal(run('terminalBusy'),false);
    const realTimer=context.setTimeout;
    context.setTimeout=(callback,delay)=>{if(delay===1000)queueMicrotask(callback);return 1;};
    context.Date=class extends Date {static now(){this.tick=(this.tick||0)+4000;return this.tick;}};
    let polls=0;context.fetch=async(url,options={})=>{if(options.method!=='POST')polls++;return {ok:true,status:200,json:async()=>({pending:true})};};
    document.getElementById('trmCmd').value='status';
    await run('trmSend()');
    assert.ok(polls>0,'pending command must poll the actual GET path');
    assert.equal(consoleLines.at(-1),run("t('commandUnknown')"),'pending timeout reports unknown outcome');
    assert.equal(run('terminalBusy'),false);
    context.setTimeout=realTimer;context.Date=Date;
    run('trmAppend=appendBeforeTest;LNG="tr";');
    console.log('PASS:',label,'- operator messages, drafts, UTC, read/save state, console outcome');
    for (const error of ['Invalid credentials',
                         'Too many attempts, try again later']) {
        document.getElementById('loginUser').value = 'admin';
        document.getElementById('loginPass').value = 'wrong';
        context.fetch = async () => ({ok: false, status: 401,
            json: async () => ({success: false, error})});
        await run('doLogin()');
        assert.equal(document.getElementById('loginErr').textContent,run(error==='Invalid credentials'?"t('loginInvalid')":"t('loginWait')"));
    }
    document.getElementById('loginPass').value = 'correct';
    context.fetch = async () => ({ok: true, status: 200,
        json: async () => ({success: true, token: 'valid', role: 'admin'})});
    await run('doLogin()');
    assert.equal(run('s_sessionToken'), 'valid');
    assert.equal(run('s_role'), 'admin');
    context.fetch = async () => ({ok: false, status: 401,
        json: async () => {throw new Error('invalid JSON');}});
    document.getElementById('loginPass').value = 'wrong';
    await run('doLogin()');
    assert.equal(document.getElementById('loginErr').textContent,
                 run("t('tLoginFail')"));
    assert.equal(run('s_sessionToken'), 'valid');
    await assert.rejects(run("api('/config/device')"));
    assert.equal(run('s_sessionToken'), null);
    assert.equal(document.getElementById('loginModal').style.display, 'flex');
    console.log('PASS:', label, '- navigation, RF confirmed save/sequence, faults, languages, config saves, device cache/failure, login 401');

}

async function checkFirmwareLogin(html, label) {
    const elements = new Map();
    const document = {
        getElementById(id) {
            if (!elements.has(id)) elements.set(id, {
                value: '', textContent: '', style: {}, dataset: {},
                classList: {toggle() {}, add() {}, remove() {}},
                children:[],appendChild(child) {this.children.push(child);}, addEventListener() {}
            });
            return elements.get(id);
        },
        querySelectorAll: () => [], addEventListener() {},
        createElement: () => ({}), documentElement: {}
    };
    const storage = new Map();
    const window = {addEventListener() {}};
    const context = vm.createContext({
        window,document, console,
        localStorage: {getItem: () => 'tr', setItem() {}},
        sessionStorage: {getItem: key => storage.get(key) ?? null,
            setItem: (key, value) => storage.set(key, value),
            removeItem: key => storage.delete(key)},
        location: {search: ''}, AbortController,confirm:()=>true,
        setTimeout: () => 1, clearTimeout() {}
    });
    vm.runInContext(html.match(/<script[^>]*>([\s\S]*?)<\/script>/i)[1], context);
    const run = code => vm.runInContext(code, context);
    for (const error of ['Invalid credentials',
                         'Too many attempts, try again later']) {
        document.getElementById('loginUser').value = 'admin';
        document.getElementById('loginPass').value = 'wrong';
        context.fetch = async () => ({ok: false, status: 401,
            json: async () => ({success: false, error})});
        await run('doLogin()');
        assert.equal(document.getElementById('lerr').textContent,run(error==='Invalid credentials'?"t('loginInvalid')":"t('loginWait')"));
    }
    document.getElementById('loginPass').value = 'correct';
    context.fetch = async url => ({ok: true, status: 200,
        json: async () => url === '/auth/login'
            ? {success: true, token: 'valid'} : {ready: false}});
    await run('doLogin()');
    assert.equal(run('s_token'), 'valid');
    assert.equal(document.getElementById('mainCard').style.display, '');
    document.getElementById('loginPass').value = 'wrong';
    context.fetch = async () => ({ok: false, status: 401,
        json: async () => {throw new Error('invalid JSON');}});
    await run('doLogin()');
    assert.equal(document.getElementById('lerr').textContent,
                 run("t('connError')"));
    assert.equal(run('s_token'), 'valid');
    await assert.rejects(run("apiFetch('/fw_status')"));
    assert.equal(run('s_token'), null);
    assert.equal(document.getElementById('loginCard').style.display, '');
    for(const language of ['tr','en']){
        run(`LNG='${language}'`);
        for(const response of [
            {ok:true,status:200,json:async()=>({status:'ok'})},
            {ok:true,status:200,json:async()=>({status:'error',error:'not supported'})},
            {ok:false,status:500},
            {ok:true,status:200,json:async()=>{throw new Error('malformed JSON')}}
        ]){
            context.fetch=async()=>response;
            await run('doReboot()');
            const result=document.getElementById('actionResult');
            if(response.ok&&await response.json().then(x=>x.status==='ok',()=>false)){
                assert.equal(result.textContent,run("t('mRebootSent')"));
                assert.equal(result.className,'sec done');
            }else{
                assert.notEqual(result.textContent,run("t('mRebootSent')"));
                assert.notEqual(result.className,'sec done');
            }
        }
        context.fetch=async()=>{throw new Error('connection lost')};
        await run('doReboot()');
        assert.equal(document.getElementById('actionResult').textContent,run("t('rebootUnknown')"));
        run("setPhase('DONE')");
        assert.ok(document.getElementById('phase').textContent.includes(run("t('phaseDone')")));
        assert.ok(!run("t('forceRestart')").includes(language==='tr'?'yeniden başlat':'Force restart'));
        context.confirm=()=>false;let posts=0;
        context.fetch=async()=>{posts++;return {};};
        await run('doReboot()');assert.equal(posts,0,'cancelled reboot sends no POST');
        context.confirm=()=>true;
    }
    console.log('PASS:', label, '- firmware login 401, success, malformed JSON, protected endpoint');
}

(async () => {
    const root = path.resolve(__dirname, '../../..');
    await checkPage(fs.readFileSync(path.join(root, 'web-page/index.html'), 'utf8'), 'source');
    const source = fs.readFileSync(path.join(root, 'Application/web-server/index_html.c'), 'utf8');
    const bytes = Buffer.from([...source.split('};')[0].matchAll(/0x([0-9a-f]{2})/gi)]
        .map(match => parseInt(match[1], 16)));
    await checkPage(zlib.gunzipSync(bytes).toString('utf8'), 'embedded');
    await checkFirmwareLogin(fs.readFileSync(path.join(root,
        'web-page/fw_update.html'), 'utf8'), 'source');
    const firmware = fs.readFileSync(path.join(root,
        'Application/web-server/fw_update_html.c'), 'utf8');
    const firmwareBytes = Buffer.from([...firmware.split('};')[0]
        .matchAll(/0x([0-9a-f]{2})/gi)].map(match => parseInt(match[1], 16)));
    await checkFirmwareLogin(zlib.gunzipSync(firmwareBytes).toString('utf8'),
                             'embedded');
})().catch(error => { console.error(error); process.exitCode = 1; });
