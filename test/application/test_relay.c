/*
 * test_relay.c
 *
 *  Created on: Sep 28, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Verifies relay command handling and peak-to-hold timing.
 */

#include "unity.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "clock-arch.h"
#include "mock_relay_pwm.h"
#include "mock_elog.h"
#include "mock_shell.h"
#include "mock_utils.h"
#include "mock_settings.h"
#include "relay.h"

#define TEST_PEAK_TICKS \
    (((uint32_t)RELAY_PEAK_TIME_MS * (uint32_t)CLOCK_CONF_SECOND) / 1000U)

struct process;
struct etimer;
typedef void *process_data_t;

static clock_time_t fake_now;
static uint32_t process_start_count;
static uint32_t process_poll_count;
static uint32_t pwm_init_count;
static uint16_t duty[RELAY_CH_COUNT];
static uint32_t duty_set_count[RELAY_CH_COUNT];
static uint32_t timer_set_count;
static uint32_t timer_stop_count;
static clock_time_t timer_interval;
static shell_cmd_t registered_command;
static uint32_t shell_register_count;
static int parsed_channel;
static uint8_t saved_states;
static uint32_t save_count;
static bool reject_save;

static uint8_t get_states_callback(int call_count)
{
    (void)call_count;
    return saved_states;
}

static bool save_states_callback(uint8_t states, int call_count)
{
    (void)call_count;
    save_count++;
    if (reject_save)
    {
        return false;
    }
    saved_states = states;
    return true;
}

void relay_test_apply_commands(void);
void relay_test_service_timer(void);

clock_time_t clock_time(void)
{
    return fake_now;
}

void process_start(struct process *process, process_data_t data)
{
    (void)process;
    (void)data;
    process_start_count++;
}

void process_poll(struct process *process)
{
    (void)process;
    process_poll_count++;
}

void etimer_set(struct etimer *timer, clock_time_t interval)
{
    (void)timer;
    timer_interval = interval;
    timer_set_count++;
}

void etimer_stop(struct etimer *timer)
{
    (void)timer;
    timer_stop_count++;
}

static void pwm_init_callback(int call_count)
{
    (void)call_count;
    pwm_init_count++;
}

static void set_duty_callback(relay_pwm_channel_t channel,
                              uint16_t duty_permille,
                              int call_count)
{
    (void)call_count;
    duty[channel] = duty_permille;
    duty_set_count[channel]++;
}

static int register_command_callback(const shell_cmd_t *command,
                                     int call_count)
{
    (void)call_count;
    registered_command = *command;
    shell_register_count++;
    return 0;
}

static int parse_channel_callback(const char *text, int call_count)
{
    (void)text;
    (void)call_count;
    return parsed_channel;
}

void setUp(void)
{
    shell_get_session_level_IgnoreAndReturn(SHELL_LVL_SUPER_USER);
    elog_log_relay_change_Ignore();
    fake_now = 0U;
    process_start_count = 0U;
    process_poll_count = 0U;
    pwm_init_count = 0U;
    timer_set_count = 0U;
    timer_stop_count = 0U;
    timer_interval = 0U;
    shell_register_count = 0U;
    parsed_channel = 1;
    saved_states = 0U;
    save_count = 0U;
    reject_save = false;
    settings_get_relay_states_StubWithCallback(get_states_callback);
    settings_save_relay_states_StubWithCallback(save_states_callback);
    (void)memset(duty, 0, sizeof(duty));
    (void)memset(duty_set_count, 0, sizeof(duty_set_count));
    (void)memset(&registered_command, 0, sizeof(registered_command));

    relay_pwm_init_StubWithCallback(pwm_init_callback);
    relay_pwm_set_duty_StubWithCallback(set_duty_callback);
    shell_register_command_StubWithCallback(register_command_callback);
    xstrtoi_StubWithCallback(parse_channel_callback);

    relay_init();
}

void tearDown(void)
{
}

void test_relay_init_starts_off_and_registers_shell_command(void)
{
    TEST_ASSERT_EQUAL_UINT32(1U, pwm_init_count);
    TEST_ASSERT_EQUAL_UINT32(1U, process_start_count);
    TEST_ASSERT_EQUAL_UINT32(1U, shell_register_count);
    TEST_ASSERT_EQUAL_STRING("relay", registered_command.cmd);
    TEST_ASSERT_NOT_NULL(registered_command.func);
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_2]);
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_2));
}

void test_relay_set_rejects_invalid_channels(void)
{
    relay_set((relay_channel_t)RELAY_CH_COUNT, true);
    relay_set((relay_channel_t)-1, true);

    TEST_ASSERT_EQUAL_UINT32(0U, process_poll_count);
    TEST_ASSERT_FALSE(relay_is_on((relay_channel_t)RELAY_CH_COUNT));
    TEST_ASSERT_FALSE(relay_is_on((relay_channel_t)-1));
}

void test_relay_pending_command_is_visible_before_process_runs(void)
{
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_1, true));
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_EQUAL_UINT32(1U, process_poll_count);

    relay_test_apply_commands();
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_1, false));
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_EQUAL_UINT32(2U, process_poll_count);
}

/* Surec calismadan gelen ters komut bekleyen komutu ezmez: Flash'a yazilmadan
 * reddedilir, ilk komut PWM'e uygulanir, uygulamadan sonra ters komut kabul
 * edilir. */
void test_relay_opposite_command_while_on_is_pending_is_rejected(void)
{
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_1, true));
    const uint32_t saves = save_count;

    TEST_ASSERT_FALSE(relay_set(RELAY_CH_1, false));
    TEST_ASSERT_EQUAL_UINT32(saves, save_count);
    TEST_ASSERT_EQUAL_UINT8(0x01U, saved_states);
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_EQUAL_UINT32(1U, process_poll_count);

    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_1]);

    TEST_ASSERT_TRUE(relay_set(RELAY_CH_1, false));
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT8(0x00U, saved_states);
}

void test_relay_opposite_command_while_off_is_pending_is_rejected(void)
{
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, true));
    relay_test_apply_commands();
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, false));
    const uint32_t saves = save_count;

    TEST_ASSERT_FALSE(relay_set(RELAY_CH_2, true));
    TEST_ASSERT_EQUAL_UINT32(saves, save_count);
    TEST_ASSERT_EQUAL_UINT8(0x00U, saved_states);
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_2));

    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_2]);
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, true));
}

/* Ayni yondeki tekrar komut eskisi gibi kabul edilir; diger kanal bekleyen
 * komuttan etkilenmez. */
void test_relay_same_direction_and_other_channel_are_accepted_while_pending(void)
{
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_1, true));
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_1, true));
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, true));
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, true));
    TEST_ASSERT_EQUAL_UINT8(0x03U, saved_states);

    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_2]);
}

void test_relay_on_applies_peak_and_arms_full_interval(void)
{
    fake_now = 250U;
    relay_set(RELAY_CH_1, true);
    relay_test_apply_commands();

    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE,
                             duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT32(1U, timer_set_count);
    TEST_ASSERT_EQUAL_UINT32(TEST_PEAK_TICKS, timer_interval);
}

void test_relay_stays_at_peak_until_deadline_then_changes_to_hold(void)
{
    fake_now = 100U;
    relay_set(RELAY_CH_1, true);
    relay_test_apply_commands();
    timer_set_count = 0U;

    fake_now = (clock_time_t)(100U + TEST_PEAK_TICKS - 1U);
    relay_test_service_timer();
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE,
                             duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT32(1U, timer_set_count);
    TEST_ASSERT_EQUAL_UINT32(1U, timer_interval);

    fake_now++;
    relay_test_service_timer();
    TEST_ASSERT_EQUAL_UINT16(RELAY_HOLD_DUTY_PERMILLE,
                             duty[RELAY_CH_1]);
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_EQUAL_UINT32(1U, timer_stop_count);
}

void test_relay_service_timer_hold_duty_is_reduced_below_peak(void)
{
    /* Kaynak: relay.h Doxygen sozlesmesi - PEAK %100 (1000 permille)
     * surulur, HOLD bobin gucunu azaltmak icin dusurulur ama kontaklari
     * kapali tutar. Kesin HOLD degeri donanim testine kadar gecicidir;
     * bu nedenle yalniz 0 < HOLD < 1000 siniri dogrulanir. */
    fake_now = 100U;
    relay_set(RELAY_CH_1, true);
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(1000U, duty[RELAY_CH_1]);

    fake_now = (clock_time_t)(100U + TEST_PEAK_TICKS);
    relay_test_service_timer();
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_LESS_THAN_UINT16(1000U, duty[RELAY_CH_1]);
    TEST_ASSERT_GREATER_THAN_UINT16(0U, duty[RELAY_CH_1]);
}

void test_relay_off_cancels_peak_and_stops_timer(void)
{
    relay_set(RELAY_CH_1, true);
    relay_test_apply_commands();
    timer_stop_count = 0U;

    relay_set(RELAY_CH_1, false);
    relay_test_apply_commands();

    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_1]);
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_EQUAL_UINT32(1U, timer_stop_count);
}

void test_relay_timer_tracks_nearest_of_two_peak_deadlines(void)
{
    relay_set(RELAY_CH_1, true);
    relay_test_apply_commands();

    fake_now = 400U;
    relay_set(RELAY_CH_2, true);
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT32(TEST_PEAK_TICKS - 400U, timer_interval);

    fake_now = TEST_PEAK_TICKS;
    relay_test_service_timer();
    TEST_ASSERT_EQUAL_UINT16(RELAY_HOLD_DUTY_PERMILLE,
                             duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE,
                             duty[RELAY_CH_2]);
    TEST_ASSERT_EQUAL_UINT32(400U, timer_interval);
}

void test_relay_deadline_handles_clock_wraparound(void)
{
    fake_now = UINT32_MAX - 500U;
    relay_set(RELAY_CH_1, true);
    relay_test_apply_commands();

    fake_now = 498U;
    relay_test_service_timer();
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE,
                             duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT32(1U, timer_interval);

    fake_now = 499U;
    relay_test_service_timer();
    TEST_ASSERT_EQUAL_UINT16(RELAY_HOLD_DUTY_PERMILLE,
                             duty[RELAY_CH_1]);
}

/**
 * @brief Kullanici oturumu role kumandasi veremez; durum okumasi acik kalir.
 */
void test_relay_shell_on_off_requires_admin(void)
{
    char *status[] = { "relay", "status" };
    char *on[] = { "relay", "2", "on" };

    shell_get_session_level_StopIgnore();
    shell_get_session_level_IgnoreAndReturn(SHELL_LVL_USER);

    TEST_ASSERT_EQUAL_INT(0, registered_command.func(2, status));
    TEST_ASSERT_EQUAL_INT(-1, registered_command.func(3, on));
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_2));
}

void test_relay_shell_validates_arguments_and_sets_selected_channel(void)
{
    char *missing[] = { "relay" };
    char *status[] = { "relay", "status" };
    char *missing_action[] = { "relay", "1" };
    char *on[] = { "relay", "2", "on" };
    char *off[] = { "relay", "2", "off" };
    char *invalid_action[] = { "relay", "2", "toggle" };

    TEST_ASSERT_EQUAL_INT(-1, registered_command.func(1, missing));
    TEST_ASSERT_EQUAL_INT(0, registered_command.func(2, status));
    TEST_ASSERT_EQUAL_INT(-1,
                          registered_command.func(2, missing_action));

    parsed_channel = 0;
    TEST_ASSERT_EQUAL_INT(-1, registered_command.func(3, on));
    parsed_channel = 3;
    TEST_ASSERT_EQUAL_INT(-1, registered_command.func(3, on));
    parsed_channel = 2;
    TEST_ASSERT_EQUAL_INT(-1,
                          registered_command.func(3, invalid_action));
    TEST_ASSERT_EQUAL_INT(0, registered_command.func(3, on));
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_2));
    /* Ters komut, ON uygulanmadan reddedilir. */
    TEST_ASSERT_EQUAL_INT(-1, registered_command.func(3, off));
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_2));
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_INT(0, registered_command.func(3, off));
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_2));
}

void test_relay_restores_both_channels_through_peak_and_hold(void)
{
    saved_states = 3U;
    relay_init();
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_2));
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_1]);
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_2]);
    fake_now = TEST_PEAK_TICKS;
    relay_test_service_timer();
    TEST_ASSERT_EQUAL_UINT16(RELAY_HOLD_DUTY_PERMILLE, duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT16(RELAY_HOLD_DUTY_PERMILLE, duty[RELAY_CH_2]);
}

/* Cikis koruma karari settings_init icindedir (test_settings); role modulu
 * yalniz settings_get_relay_states degerini uygular. */
void test_relay_init_with_no_saved_state_starts_off(void)
{
    saved_states = 0U;
    relay_init();
    relay_test_apply_commands();
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_2));
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_1]);
}

/* F16: fabrika ayarindan once cikislar surec beklenmeden birakilir, bekleyen
 * ON komutu ezilir ve kalici kayit yapilmaz. */
void test_relay_all_off_releases_outputs_now_without_persisting(void)
{
    saved_states = 3U;
    relay_init();
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_1]);
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, true));
    reject_save = true;

    relay_all_off();

    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_2]);
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_FALSE(relay_is_on(RELAY_CH_2));
    TEST_ASSERT_EQUAL_UINT8(3U, saved_states);
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_2]);
}

void test_relay_save_failure_leaves_command_and_pwm_unchanged(void)
{
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_1, true));
    relay_test_apply_commands();
    reject_save = true;
    TEST_ASSERT_FALSE(relay_set(RELAY_CH_1, false));
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));
    TEST_ASSERT_EQUAL_UINT8(1U, saved_states);
    relay_test_apply_commands();
    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_1]);
}

void test_relay_logs_only_applied_on_off_transitions(void)
{
    elog_log_relay_change_StopIgnore();
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, true));
    elog_log_relay_change_Expect(2U, true);
    relay_test_apply_commands();
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, true));
    relay_test_apply_commands();
    fake_now += TEST_PEAK_TICKS;
    relay_test_service_timer();
    TEST_ASSERT_TRUE(relay_set(RELAY_CH_2, false));
    elog_log_relay_change_Expect(2U, false);
    relay_test_apply_commands();
}

/*** end of file ***/
