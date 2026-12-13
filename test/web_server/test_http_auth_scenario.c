/*
 * test_http_auth_scenario.c
 *
 *  Created on: Oct 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Real HTTP login, session replacement, lockout and hardware RNG fallback.
 */
#include "unity.h"
#include "../support/http_handler_platform.inc"
#include "mock_stm32u3xx_hal_rng.h"
#include "device_auth.h"
#include "settings_fake.h"
#include "auth_defaults_fixture.h"
TEST_SOURCE_FILE("bsp_random.c")
TEST_SOURCE_FILE("device_auth.c")
TEST_SOURCE_FILE("hmac_sha256.c")
TEST_SOURCE_FILE("sha256.c")
TEST_SOURCE_FILE("json.c")
TEST_SOURCE_FILE("xprintf.c")
RNG_HandleTypeDef hrng;
uint32_t test_rng_flags;
static uint32_t test_tick = 123456U;
static uint32_t random_counter = 1U;
static bool entropy_ok = true;
static int response_status;
static char output[512];
/* AUTH blogu settings_fake.c'dedir; kayit adayi bloga yazilir. */
#define records (settings_fake_auth()->record)
uint32_t bsp_get_tick(void)
{
    return test_tick;
}
void gsm_get_rxtx_counters(uint32_t *tx, uint32_t *rx)
{
    *tx = 4096U;
    *rx = 1024U;
}
uint32_t gsm_get_ip_addr(void)
{
    return 0x0A000018U;
}
uint32_t gsm_get_web_client_ip(void)
{
    return 0U;
}
void elog_log_web_login_fail(uint32_t ip)
{
    (void)ip;
}
void http_send_error(int code, const char *text)
{
    (void)text;
    response_status = code;
}
void http_send_bad_request(void)
{
    response_status = 400;
}
static char sent_body[512];
/* Gonderilen govdeyi sozlesme testleri icin saklar. */
static void capture_body(const char *body, int length)
{
    sent_body[0] = '\0';
    if ((body != NULL) && (length > 0) && ((size_t)length < sizeof(sent_body))) {
        memcpy(sent_body, body, (size_t)length);
        sent_body[length] = '\0';
    }
}
void http_send_json(const char *body, int length)
{
    response_status = 200;
    capture_body(body, length);
}
void http_send_response(int status, const char *reason, const char *type, const char *body, int length)
{
    (void)reason;
    (void)type;
    response_status = status;
    capture_body(body, length);
}
static HAL_StatusTypeDef hardware_random(RNG_HandleTypeDef *handle, uint32_t *word, int call)
{
    (void)handle;
    (void)call;
    if (!entropy_ok)
        return HAL_ERROR;
    *word = random_counter++;
    return HAL_OK;
}
#include "../../Application/web-server/http_handlers.c"
static char saved_token[HTTP_SESSION_TOKEN_SIZE];
static char query[40];

static void check_login_input_preserves_session(void)
{
    handler_state.tx_buffer = output;
    handler_state.tx_buffer_size = sizeof(output);
    handle_post_login(" \t{\n \"password\" : \"admin\",\r\n \"username\" : \"admin\" } \n");
    TEST_ASSERT_TRUE(response_status == 200 && http_handlers_is_admin());
    puts("PASS: whitespace and reversed credential fields authenticate");
    handle_post_login("{\"username\":\"\\u0061dmin\",\"password\":\"ad\\u006din\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    puts("PASS: escaped ASCII credentials authenticate");
    char protected_token[HTTP_SESSION_TOKEN_SIZE];
    strcpy(protected_token, handler_state.session_token);
    const char *bad_json[] = {
        "{\"username\":\"admin\"}",
        "{\"username\":\"admin\",\"password\":25}",
        "{\"username\":\"admin\",\"password\":\"admin\"} trailing",
        "{\"username\":\"admin\",\"username\":\"user\",\"password\":\"admin\"}",
        "{\"username\":\"admin\",\"password\":\"admin\",}",
        "{\"username\":\"admin\\u0000junk\",\"password\":\"admin\"}",
        "{\"username\":\"admin\",\"password\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}"};
    for (size_t i = 0U; i < sizeof(bad_json) / sizeof(bad_json[0]); i++)
    {
        login_lock_reset(); /* Independent input cases; lockout is checked below. */
        handle_post_login(bad_json[i]);
        TEST_ASSERT_TRUE(strcmp(protected_token, handler_state.session_token) == 0);
        TEST_ASSERT_TRUE(handler_state.is_authenticated);
    }
    puts("PASS: malformed credentials preserve the existing session");
}

static void check_session_replacement_and_fallback(void)
{
    test_tick += LOGIN_LOCKOUT_MS;
    handle_post_logout();
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    TEST_ASSERT_FALSE(device_auth_set_password(AUTH_ACCOUNT_ADMIN, "bad\x1B" "secret"));
    TEST_ASSERT_TRUE(strlen(handler_state.session_token) == 32U);
    char first_token[HTTP_SESSION_TOKEN_SIZE];
    strcpy(first_token, handler_state.session_token);
    snprintf(query, sizeof(query), "t=%s", first_token);
    handler_state.is_authenticated = false;
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    puts("PASS: configured admin password and new token authenticate");
    http_handlers_set_auth_from_token("t=5A5BE221");
    TEST_ASSERT_TRUE(!http_handlers_is_admin());
    puts("PASS: old tick-derived 8-digit token rejected");
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    TEST_ASSERT_TRUE(strcmp(first_token, handler_state.session_token) != 0);
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(!http_handlers_is_admin());
    puts("PASS: relogin invalidates previous token");
    strcpy(saved_token, handler_state.session_token);
    snprintf(query, sizeof(query), "t=%s", saved_token);
    entropy_ok = false;
    handle_post_login("{\"username\":\"user\",\"password\":\"user11\"}");
    TEST_ASSERT_TRUE(response_status == 200 && handler_state.is_authenticated);
    TEST_ASSERT_TRUE(!http_handlers_is_admin());
    TEST_ASSERT_TRUE(strcmp(saved_token, handler_state.session_token) != 0);
    TEST_ASSERT_TRUE(strcmp(handler_state.username, "user") == 0);
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(!handler_state.is_authenticated);
    snprintf(query, sizeof(query), "t=%s", handler_state.session_token);
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(handler_state.is_authenticated && !http_handlers_is_admin());
    puts("PASS: RNG failure creates authenticated user fallback and replaces old token");
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(response_status == 200 && http_handlers_is_admin());
    puts("PASS: valid admin credentials can create fallback session");
}

static void check_expiry_logout_and_lockout(void)
{
    strcpy(saved_token, handler_state.session_token);
    handle_post_login("{\"username\":\"admin\",\"password\":\"wrong\"}");
    TEST_ASSERT_TRUE(strcmp(saved_token, handler_state.session_token) == 0);
    TEST_ASSERT_TRUE(response_status == 401);
    puts("PASS: invalid credentials do not create a fallback session (HTTP 401)");
    handle_post_logout();
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(response_status == 200 && http_handlers_is_admin());
    TEST_ASSERT_TRUE(strlen(handler_state.session_token) == 32U);
    strcpy(saved_token, handler_state.session_token);
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(strcmp(saved_token, handler_state.session_token) != 0);
    puts("PASS: repeated fallback logins at the same tick create different tokens");
    entropy_ok = true;
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    snprintf(query, sizeof(query), "t=%s", handler_state.session_token);
    test_tick += HTTP_SESSION_TIMEOUT_MS + 1U;
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(!http_handlers_is_admin());
    TEST_ASSERT_TRUE(handler_state.session_token[0] == '\0');
    puts("PASS: expired token rejected and cleared");
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    handle_post_logout();
    TEST_ASSERT_TRUE(!http_handlers_is_admin());
    TEST_ASSERT_TRUE(handler_state.session_token[0] == '\0');
    puts("PASS: logout clears session");
    for (unsigned int i = 0U; i < 5U; i++)
        handle_post_login("{\"username\":\"admin\",\"password\":\"wrong\"}");
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(!http_handlers_is_admin());
    test_tick += LOGIN_LOCKOUT_MS;
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    puts("PASS: login lockout still works and expires");
}

void test_login_session_replacement_expiry_lockout_and_fallback(void)
{
    check_login_input_preserves_session();
    check_session_replacement_and_fallback();
    check_expiry_logout_and_lockout();
}

void setUp(void)
{
    settings_fake_reset();
    records[AUTH_ACCOUNT_ADMIN] = (auth_record_t){
        .salt = AUTH_DEFAULT_ADMIN_SALT, .digest = AUTH_DEFAULT_ADMIN_DIGEST
    };
    records[AUTH_ACCOUNT_FACTORY] = (auth_record_t){
        .salt = AUTH_DEFAULT_FACTORY_SALT, .digest = AUTH_DEFAULT_FACTORY_DIGEST
    };
    handler_state.tx_buffer = output;
    handler_state.tx_buffer_size = sizeof(output);
    handler_state.is_authenticated = false;
    handler_state.session_token[0] = '\0';
    entropy_ok = true;
    login_lock_reset();
    HAL_RNG_GenerateRandomNumber_Stub(hardware_random);
}

/**
 * @brief Web idle istisnasi yalniz dogrulanmis baglantiya ve oturum suresine baglidir.
 *
 * Kaynak: WS-01; gsm_engine.c web T2 kapatmasini bu fonksiyonla atlar.
 */
void test_session_active_follows_authenticated_connection_and_timeout(void)
{
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    snprintf(query, sizeof(query), "t=%s", handler_state.session_token);

    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_session_active());

    /* Oturum acikken token'siz gelen istek muafiyet almaz. */
    http_handlers_set_auth_from_token(NULL);
    TEST_ASSERT_FALSE(http_handlers_session_active());
    TEST_ASSERT_TRUE(handler_state.session_token[0] != '\0');

    /* Baglanti kapaninca muafiyet biter, oturum korunur. */
    http_handlers_set_auth_from_token(query);
    http_handlers_reset();
    TEST_ASSERT_FALSE(http_handlers_session_active());

    /* Istek gelmeden oturum suresi dolunca muafiyet kendiliginden biter. */
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_session_active());
    test_tick += HTTP_SESSION_TIMEOUT_MS;
    TEST_ASSERT_TRUE(http_handlers_session_active());
    test_tick += 1U;
    TEST_ASSERT_FALSE(http_handlers_session_active());
}

/**
 * @brief Logout istegindeki token kontrolu aktif oturumu korur.
 *
 * Router logout'u yalniz http_handlers_is_authenticated() true ise
 * handle_post_logout'a iletir (test_http_rf_group_routes.c). Burada gercek
 * token kontrolunun token'siz ve yanlis token'li istekte oturumu silmedigi,
 * gecerli token ile logout'un oturumu bitirdigi dogrulanir.
 */
void test_logout_token_check_preserves_session_unless_token_is_valid(void)
{
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    strcpy(saved_token, handler_state.session_token);
    snprintf(query, sizeof(query), "t=%s", saved_token);

    /* Token'siz logout istegi: gecit reddeder, oturum korunur. */
    http_handlers_set_auth_from_token(NULL);
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
    TEST_ASSERT_EQUAL_STRING(saved_token, handler_state.session_token);
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_is_admin());

    /* Yanlis token'li logout istegi: gecit reddeder, oturum korunur. */
    http_handlers_set_auth_from_token("t=00000000000000000000000000000000");
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
    TEST_ASSERT_EQUAL_STRING(saved_token, handler_state.session_token);
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_is_admin());

    /* Gecerli token ile logout oturumu bitirir; eski token artik gecmez. */
    handle_post_logout();
    TEST_ASSERT_EQUAL_INT(200, response_status);
    TEST_ASSERT_TRUE(handler_state.session_token[0] == '\0');
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
}

void test_legacy_admin_password_is_rejected_and_default_password_logs_in(void)
{
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin60\"}");
    TEST_ASSERT_EQUAL_INT(401, response_status);
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());

    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_EQUAL_INT(200, response_status);
    TEST_ASSERT_TRUE(http_handlers_is_admin());
}

void test_factory_can_change_admin_password_from_web(void)
{
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    handle_post_password("{\"username\":\"factory-admin\",\"password\":\"admin\",\"newPassword\":\"changed\"}");
    TEST_ASSERT_EQUAL_INT(403, response_status);
    TEST_ASSERT_TRUE(device_auth_verify(AUTH_ACCOUNT_FACTORY, "factory-admin"));

    handle_post_login("{\"username\":\"factory-admin\",\"password\":\"factory-admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    handle_post_password("{\"username\":\"admin\",\"password\":\"factory-admin\",\"newPassword\":\"new-admin\"}");
    TEST_ASSERT_EQUAL_INT(200, response_status);
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    TEST_ASSERT_FALSE(device_auth_verify(AUTH_ACCOUNT_ADMIN, "admin"));
    TEST_ASSERT_TRUE(device_auth_verify(AUTH_ACCOUNT_ADMIN, "new-admin"));

    handle_post_login("{\"username\":\"admin\",\"password\":\"new-admin\"}");
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    snprintf(query, sizeof(query), "t=%s", handler_state.session_token);
    TEST_ASSERT_TRUE(device_auth_set_password(AUTH_ACCOUNT_ADMIN, "from-usb"));
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
}

/* Kaynak: commit ab292ed "login deneme kilidi ekle (5 hatali giris -> 60 sn
 * blok)" ve kullanici karari 2026-12-06 (O2 genel kilit kabul edilmis risk,
 * mevcut 5 hata / 60 s davranisi korunur). */
#define CONTRACT_LOCK_FAILURE_COUNT    5U
#define CONTRACT_LOCKOUT_MS            60000U

/* Kaynak: README.md 8.1 ve kullanim kilavuzu bolum 5: oturum 15 dakika
 * islemsizlikte kapanir (15 * 60 * 1000 ms). */
#define CONTRACT_SESSION_IDLE_MS       900000U

/* Kaynak: http_session_token.h ve web istemcisi; token 32 hex karakterdir. */
#define CONTRACT_TOKEN_LEN             32U

static const char admin_login[]  = "{\"username\":\"admin\",\"password\":\"admin\"}";
static const char wrong_login[]  = "{\"username\":\"admin\",\"password\":\"wrong\"}";

/* Yanit govdesindeki "token" degerini kopyalar; bulunamazsa bos dizi birakir. */
static void copy_body_token(char *token, size_t token_size)
{
    static const char key[] = "\"token\":\"";
    const char *start = strstr(sent_body, key);
    size_t length = 0U;

    token[0] = '\0';
    if (start == NULL) {
        return;
    }

    start += sizeof(key) - 1U;
    while ((start[length] != '\0') && (start[length] != '"') && (length < (token_size - 1U))) {
        token[length] = start[length];
        length++;
    }
    token[length] = '\0';
}

static bool is_hex_text(const char *text)
{
    for (size_t i = 0U; text[i] != '\0'; i++)
    {
        const char ch = text[i];
        const bool is_hex = ((ch >= '0') && (ch <= '9')) || ((ch >= 'A') && (ch <= 'F')) ||
                            ((ch >= 'a') && (ch <= 'f'));
        if (!is_hex) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Dort hatali deneme kilitlemez; besinci hata dogru parolayi da reddeder.
 */
void test_handle_post_login_locks_on_fifth_consecutive_failure(void)
{
    for (uint32_t attempt = 0U; attempt < (CONTRACT_LOCK_FAILURE_COUNT - 1U); attempt++)
    {
        handle_post_login(wrong_login);
        TEST_ASSERT_EQUAL_INT(401, response_status);
    }
    handle_post_login(admin_login);
    TEST_ASSERT_EQUAL_INT(200, response_status);
    TEST_ASSERT_TRUE(http_handlers_is_admin());

    /* Basarili giris sayaci sifirlar; yeni seride besinci hata kilitler. */
    handle_post_logout();
    for (uint32_t attempt = 0U; attempt < CONTRACT_LOCK_FAILURE_COUNT; attempt++) {
        handle_post_login(wrong_login);
    }
    handle_post_login(admin_login);
    TEST_ASSERT_EQUAL_INT(401, response_status);
    TEST_ASSERT_NOT_NULL(strstr(sent_body, "Too many attempts"));
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
    TEST_ASSERT_EQUAL_CHAR('\0', handler_state.session_token[0]);
}

/**
 * @brief Kilit 60 saniye surer; sure dolunca dogru parola kabul edilir.
 */
void test_handle_post_login_lockout_lasts_sixty_seconds(void)
{
    for (uint32_t attempt = 0U; attempt < CONTRACT_LOCK_FAILURE_COUNT; attempt++) {
        handle_post_login(wrong_login);
    }

    test_tick += CONTRACT_LOCKOUT_MS - 1U;
    handle_post_login(admin_login);
    TEST_ASSERT_EQUAL_INT(401, response_status);
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());

    test_tick += 1U;
    handle_post_login(admin_login);
    TEST_ASSERT_EQUAL_INT(200, response_status);
    TEST_ASSERT_TRUE(http_handlers_is_admin());
}

/**
 * @brief Etkin oturum suresi uzatir; 15 dakikayi asan bosluk oturumu kapatir.
 */
void test_http_handlers_set_auth_from_token_expires_after_fifteen_idle_minutes(void)
{
    handle_post_login(admin_login);
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    snprintf(query, sizeof(query), "t=%s", handler_state.session_token);

    /* 15 dakikadan kisa bosluklar oturumu korur ve sureyi yeniler. */
    test_tick += CONTRACT_SESSION_IDLE_MS - 60000U;
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    test_tick += CONTRACT_SESSION_IDLE_MS - 60000U;
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_is_admin());
    TEST_ASSERT_TRUE(http_handlers_session_active());

    /* Son istekten sonra 15 dakikayi asan bosluk. */
    test_tick += CONTRACT_SESSION_IDLE_MS + 1U;
    TEST_ASSERT_FALSE(http_handlers_session_active());
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
    TEST_ASSERT_EQUAL_CHAR('\0', handler_state.session_token[0]);

    /* Suresi dolan token geri donmez. */
    test_tick += 1U;
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
}

/**
 * @brief Giris yaniti istemcinin sonraki isteklerde kullanacagi token'i ve rolu tasir.
 *
 * Kaynak: web-page/index.html giris akisi r.token ve r.role alanlarini okur,
 * token'i ?t= ile geri gonderir.
 */
void test_handle_post_login_body_carries_usable_token_and_role(void)
{
    char token[HTTP_SESSION_TOKEN_SIZE + 8U];

    handle_post_login(admin_login);
    TEST_ASSERT_EQUAL_INT(200, response_status);
    TEST_ASSERT_NOT_NULL(strstr(sent_body, "\"success\":true"));
    TEST_ASSERT_NOT_NULL(strstr(sent_body, "\"role\":\"admin\""));
    copy_body_token(token, sizeof(token));
    TEST_ASSERT_EQUAL_size_t(CONTRACT_TOKEN_LEN, strlen(token));
    TEST_ASSERT_TRUE(is_hex_text(token));

    /* Govdedeki token yeni baglantida oturumu dogrular. */
    http_handlers_reset();
    snprintf(query, sizeof(query), "t=%s", token);
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_is_admin());

    /* user hesabi (parola user<IP ilk oktet + 1>) kendi rolunu alir. */
    handle_post_login("{\"username\":\"user\",\"password\":\"user11\"}");
    TEST_ASSERT_EQUAL_INT(200, response_status);
    TEST_ASSERT_NOT_NULL(strstr(sent_body, "\"role\":\"user\""));
    copy_body_token(token, sizeof(token));
    TEST_ASSERT_EQUAL_size_t(CONTRACT_TOKEN_LEN, strlen(token));
    http_handlers_reset();
    snprintf(query, sizeof(query), "t=%s", token);
    http_handlers_set_auth_from_token(query);
    TEST_ASSERT_TRUE(http_handlers_is_authenticated());
    TEST_ASSERT_FALSE(http_handlers_is_admin());
}

void tearDown(void)
{
}

/* AUTH blogu bozuk, okunamayan veya surumu farkli: hicbir parola (fabrika
 * varsayilani dahil) kabul edilmez ve parola degistirilemez. */
void test_untrusted_auth_block_rejects_every_password_and_change(void)
{
    const uint32_t revision = device_auth_revision(AUTH_ACCOUNT_ADMIN);
    settings_fake_set_auth_trusted(false);

    TEST_ASSERT_FALSE(device_auth_verify(AUTH_ACCOUNT_ADMIN, "admin"));
    TEST_ASSERT_FALSE(device_auth_verify(AUTH_ACCOUNT_FACTORY, "factory-admin"));
    TEST_ASSERT_FALSE(device_auth_set_password(AUTH_ACCOUNT_ADMIN, "new-admin"));
    TEST_ASSERT_EQUAL_UINT32(0U, settings_fake_save_count());
    TEST_ASSERT_EQUAL_UINT32(revision, device_auth_revision(AUTH_ACCOUNT_ADMIN));
    handle_post_login("{\"username\":\"admin\",\"password\":\"admin\"}");
    TEST_ASSERT_FALSE(http_handlers_is_authenticated());
}

/* Kesin basarisiz kayit eski parolayi korur ve oturumlari kapatmaz; belirsiz
 * kayit basarisiz sayilir ama oturumlar guvenli tarafta kapatilir. */
void test_password_save_failure_and_uncertain_result_contract(void)
{
    const uint32_t revision = device_auth_revision(AUTH_ACCOUNT_ADMIN);

    settings_fake_set_save_result(NVRAM_ERR_WRITE);
    TEST_ASSERT_FALSE(device_auth_set_password(AUTH_ACCOUNT_ADMIN, "new-admin"));
    TEST_ASSERT_TRUE(device_auth_verify(AUTH_ACCOUNT_ADMIN, "admin"));
    TEST_ASSERT_EQUAL_UINT32(revision, device_auth_revision(AUTH_ACCOUNT_ADMIN));

    settings_fake_set_save_result(NVRAM_ERR_UNCERTAIN);
    TEST_ASSERT_FALSE(device_auth_set_password(AUTH_ACCOUNT_ADMIN, "new-admin"));
    TEST_ASSERT_EQUAL_UINT32(revision + 1U, device_auth_revision(AUTH_ACCOUNT_ADMIN));
}

/*** end of file ***/
