/*
 * http_server.c
 *
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * @brief Main HTTP server implementation
 * 
 * Coordinates all HTTP modules:
 * - http_encoding: URL/hex encode/decode
 * - http_request_parser: Request parsing
 * - http_response: Response building
 * - http_handlers: Endpoint handlers
 */

#define CSLOG_MODULE LOG_MOD_HTTP
#include "http_server.h"
#include "http_request_parser.h"
#include "http_response.h"
#include "http_handlers.h"
#include "fw_update_html.h"
#include <string.h>
#include <stdlib.h>
#include "bsp.h"
#include "reboot.h"
#include "gsm_http_server.h"
/* ============================================================================
 * GLOBAL STATE AND BUFFERS
 * ============================================================================ */

static struct {
    /* Buffers */
    char rx_buffer[HTTP_RX_BUFFER_SIZE + 1]; /* +1: govde sonlandiricisi */
    char tx_buffer[HTTP_TX_BUFFER_SIZE];
    int rx_length;
    
    /* State */
    int (*send_function)(const void *data, int length);
    bool initialized;
    
    /* Cached parsed request (to avoid re-parsing modified buffer) */
    http_request_t cached_request;
    bool request_parsed;

    /* Tampona sigmayan istekten sonra baglanti kapanana kadar gelen veri
     * atilir; istegin kalan parcalari yeni istek sayilmaz. */
    bool discard_until_close;
} server_state;


/* ============================================================================
 * FORWARD DECLARATIONS
 * ============================================================================ */

static void route_and_handle_request(http_request_t *request);
static void reset_server_state(void);

/* W-01: consecutive 401s from the current web client before the
 * server drops the connection to free the single client slot. */
#define HTTP_UNAUTHORIZED_CLOSE_THRESHOLD 3U
static uint8_t unauthorized_streak;


/* ============================================================================
 * INITIALIZATION
 * ============================================================================ */

void http_server_init(int (*send_function)(const void *data, int length))
{
    /* Clear state */
    memset(&server_state, 0, sizeof(server_state));
    unauthorized_streak = 0U;
    
    /* Register send callback */
    server_state.send_function = send_function;
    
    /* Initialize submodules */
    http_response_init(send_function);
    http_handlers_init(server_state.tx_buffer, HTTP_TX_BUFFER_SIZE);
    
    server_state.initialized = true;
}


/* ============================================================================
 * REQUEST ROUTING
 * ============================================================================ */

static bool parse_fw_chunk_query(const char *query, uint32_t *offset, uint16_t *checksum, bool *has_checksum)
{
    bool has_offset = false;

    while ((query != NULL) && (*query != '\0'))
    {
        const char *end = strchr(query, '&');
        if (end == NULL)
        {
            end = query + strlen(query);
        }
        const char *equals = memchr(query, '=', (size_t)(end - query));
        const size_t key_len = (size_t)(((equals != NULL) ? equals : end) - query);
        const bool is_offset = ((key_len == 1U) && (query[0] == 'o')) ||
                               ((key_len == 6U) && (memcmp(query, "offset", 6U) == 0));
        const bool is_checksum = (key_len == 2U) && (memcmp(query, "cs", 2U) == 0);

        if (is_offset || is_checksum)
        {
            if ((equals == NULL) || (equals + 1 == end) ||
                (is_offset && has_offset) || (is_checksum && *has_checksum))
            {
                return false;
            }
            const uint32_t limit = is_offset ? UINT32_MAX : UINT16_MAX;
            uint32_t value = 0U;
            for (const char *digit = equals + 1; digit < end; digit++)
            {
                if ((*digit < '0') || (*digit > '9'))
                {
                    return false;
                }
                const uint32_t number = (uint32_t)(*digit - '0');
                if (value > ((limit - number) / 10U))
                {
                    return false;
                }
                value = value * 10U + number;
            }
            if (is_offset)
            {
                *offset = value;
                has_offset = true;
            }
            else
            {
                *checksum = (uint16_t)value;
                *has_checksum = true;
            }
        }
        query = (*end == '&') ? end + 1 : end;
    }
    return true;
}

static void route_and_handle_request(http_request_t *request)
{
    if (!request) {
        http_send_bad_request();
        return;
    }

    /* Restore authentication from session token embedded in query string.
     * Must run before the auth gate so token-carrying requests are accepted
     * after a socket reconnect without requiring a new login. */
    http_handlers_set_auth_from_token(request->query_string);

    /* Check authentication for protected endpoints */
    bool is_public_endpoint = false;
    
    /* Loader and direct HTML login remain public. The raw application
     * package and firmware page require the existing session token
     * in the query string (?t=...).
     * Logout de gecerli oturum token'i ister; aksi halde soket erisimi
     * olan herkes aktif oturumu kapatabilirdi. */
    if (strcmp(request->path, "/") == 0 ||
        strcmp(request->path, "/index.html") == 0 ||
        strcmp(request->path, "/loading.html") == 0 ||
        strcmp(request->path, "/auth/login") == 0) {
        is_public_endpoint = true;
    }
    
    /* Require authentication for all other endpoints */
    if (!is_public_endpoint && !http_handlers_is_authenticated()) {
    	CCSLOG(XCOLOR_RED, "[HTTP] Unauthorized access attempt to: %s\r\n", request->path);
        http_send_error(401, "Unauthorized");
        /* W-01: a client that keeps hitting protected endpoints without
         * a session holds the single web socket forever (keep-alive).
         * Drop the connection after consecutive rejections so another
         * client can connect. A valid request resets the streak. */
        unauthorized_streak++;
        if (HTTP_UNAUTHORIZED_CLOSE_THRESHOLD <= unauthorized_streak) {
            unauthorized_streak = 0;
            gsm_http_server_close_after_response();
        }
        return;
    }
    unauthorized_streak = 0;

    /* GET requests */
    if (request->method == HTTP_METHOD_GET) {

        /* Admin-only GET uclari (Y6.5): hassas konfigurasyon, konsol ve reboot.
         * user rolu yalniz izleme (status/monitor/faults) yapabilir; parolasi
         * saklanmadigi icin cihazi yeniden baslatamaz. */
        if ((strcmp(request->path, "/config/device") == 0) ||
            (strcmp(request->path, "/config/iec104") == 0) ||
            (strcmp(request->path, "/syslogs") == 0) ||
            (strcmp(request->path, "/serial") == 0) ||
            (strcmp(request->path, "/device/reboot") == 0)) {

            if (!http_handlers_is_admin()) {
                CCSLOG(XCOLOR_RED, "[HTTP] Forbidden (GET): %s\r\n", request->path);
                http_send_error(403, "Admin role required");
                return;
            }
        }

        /* Root loader and direct configuration page. */
        if ((0 == strcmp(request->path, "/")) ||
            (0 == strcmp(request->path, "/loading.html")))
        {
            handle_get_loading();
            return;
        }
        if (0 == strcmp(request->path, "/index.html.gz"))
        {
            handle_get_index_package();
            return;
        }
        if (strcmp(request->path, "/index.html") == 0) {
            handle_get_index();
            return;
        }

        /*  GET requests JSON endpoints */
        if (strcmp(request->path, "/config/iec104") == 0) {
        	handle_get_iec_config_json();
            return;
        }

        if (strcmp(request->path, "/config/modbus") == 0) {
            handle_get_modbus_config_json();
            return;
        }

        if (strcmp(request->path, "/config/rf") == 0) {
            handle_get_rf_config_json();
            return;
        }

        if (0 == strcmp(request->path, "/status/rf-group"))
        {
            handle_get_rf_group_status_json();
            return;
        }

        if (strcmp(request->path, "/discovery/rf") == 0) {
            handle_get_rf_discovery_json();
            return;
        }

        if (strcmp(request->path, "/monitor/rf/") == 0) {
            handle_get_rf_monitor_json();
            return;
        }

        if (strcmp(request->path, "/config/device") == 0) {
            handle_get_device_config_json();
            return;
        }

        if(strncmp(request->path, "/monitor/rf/", 12) == 0){
            const char *id_str = request->path + 12;
            int32_t id = id_str[0] - '0';
            handle_get_rf_monitor_line_json(id);
            return;
        }

        if (strcmp(request->path, "/status/board") == 0) {
            handle_get_board_status_json();
            return;
        }

        if (strcmp(request->path, "/syslogs") == 0) {
            http_handlers_set_query_string(request->query_string);
            handle_get_syslogs_json();
            return;
        }

        if (strcmp(request->path, "/faults") == 0) {
            http_handlers_set_query_string(request->query_string);
            handle_get_fault_records_json();
            return;
        }

        /* GET /serial - Poll for pending web shell response */
        if (strcmp(request->path, "/serial") == 0) {
            handle_get_web_shell();
            return;
        }

        if (strcmp(request->path, "/device/reboot") == 0) {
            CSLOG_WARN("[HTTP] GET /device/reboot - Rebooting device\r\n");
            const char *response_body = "{\"message\":\"Rebooting\",\"success\":true}";
            http_send_json(response_body, (int)strlen(response_body));

            reboot_system_delayed(3000);  /* Delay 3 seconds to allow response to be sent */
            return;
        }

        
        if (strcmp(request->path, "/fw_update.html") == 0) {
            handle_get_fw_update();
            return;
        }

        /* GET /fw_status - resume support */
        if (strcmp(request->path, "/fw_status") == 0) {
            handle_get_fw_status();
            return;
        }
        
        /* GET /r?... (read endpoints) */
        if (strcmp(request->path, "/r") == 0) {
            if (!request->query_string) {
                http_send_bad_request();
                return;
            }
            
            /* Set query string for handlers to access */
            http_handlers_set_query_string(request->query_string);
             
            if (strstr(request->query_string, "fwVersion") == request->query_string) {
                handle_get_fw_version();
                return;
            }
            
            /* Unknown selector */
            http_send_not_found();
            return;
        }
        
        /* Unknown GET path */
        http_send_not_found();
        return;
    }
    
    /* POST requests */
    if (request->method == HTTP_METHOD_POST) {
        
        /* POST /auth/login */
        if (strcmp(request->path, "/auth/login") == 0) {
            handle_post_login(request->body);
            return;
        }
        
        /* POST /auth/logout */
        if (strcmp(request->path, "/auth/logout") == 0) {
            handle_post_logout();
            return;
        }
        
        /* POST /echo */
        if (strcmp(request->path, "/echo") == 0) {
            handle_post_echo(request->body, request->body_length);
            return;
        }

        /* All other POST endpoints require admin role */
        if (!http_handlers_is_admin()) {
        	CCSLOG(XCOLOR_RED, "[HTTP] Forbidden: Admin role required for: %s\r\n", request->path);
            http_send_error(403, "Admin role required");
            return;
        }

        if (strcmp(request->path, "/auth/password") == 0) {
            handle_post_password(request->body);
            return;
        }

        /* POST /serial - Web shell */
        if (strcmp(request->path, "/serial") == 0) {
            handle_post_web_shell(request->body);
            return;
        }

        /*  POST requests JSON endpoints */
        if (strcmp(request->path, "/config/iec104") == 0) {
        	handle_post_iec_config_json(request->body);
            return;
        }

        if (strcmp(request->path, "/config/modbus") == 0) {
        	handle_post_modbus_config_json(request->body);
            return;
        }

        if (0 == strncmp(request->path, "/config/rf/apply/", 17U))
        {
            handle_post_rf_apply(request->path + 17U);
            return;
        }

        if (0 == strcmp(request->path, "/config/rf/abort"))
        {
            handle_post_rf_abort();
            return;
        }

        if (strcmp(request->path, "/alarm/rf/ack") == 0)
        {
            handle_post_rf_alarm_ack(request->body);
            return;
        }

        if (strcmp(request->path, "/config/rf") == 0) {
        	handle_post_rf_config_json(request->body);
            return;
        }

        if (strcmp(request->path, "/config/device") == 0) {
            handle_post_device_config_json(request->body);
            return;
        }

        if (strcmp(request->path, "/device/reboot") == 0) {
            CSLOG_WARN("[HTTP] GET /device/reboot - Rebooting device\r\n");
            const char *response_body = "{\"message\":\"Rebooting\",\"success\":true}";
            http_send_json(response_body, (int)strlen(response_body));

            reboot_system_delayed(3000);  /* Delay 3 seconds to allow response to be sent */
            return;
        }

        




        /* POST /fw_start or /s - Start firmware update (short URL for minimal overhead) */
        if (strcmp(request->path, "/fw_start") == 0 || strcmp(request->path, "/s") == 0) {
            handle_fw_start(request->body);
            return;
        }
        
        /* POST /fw_chunk?offset=X or /c?o=X&cs=Y - Receive firmware chunk (short URL) */
        if (strcmp(request->path, "/fw_chunk") == 0 || strcmp(request->path, "/c") == 0) {
            uint32_t offset = 0;
            uint16_t checksum = 0;
            bool has_checksum = false;
            
            if (!parse_fw_chunk_query(request->query_string, &offset, &checksum, &has_checksum))
            {
                http_send_bad_request();
                return;
            }
            handle_fw_chunk(offset, (const uint8_t *)request->body, (uint32_t)request->body_length,
                           has_checksum, checksum);
            return;
        }
        
        /* POST /fw_finish or /f - Finalize firmware update (short URL) */
        if (strcmp(request->path, "/fw_finish") == 0 || strcmp(request->path, "/f") == 0) {
            handle_fw_finish(request->body);
            return;
        }
        
        /* POST /fw_reboot or /rb - Reboot device (short URL) */
        if (strcmp(request->path, "/fw_reboot") == 0 || strcmp(request->path, "/rb") == 0) {
            handle_fw_reboot();
            return;
        }
        
        /* POST /fw_apply - Apply downloaded firmware via bootloader */
        if (strcmp(request->path, "/fw_apply") == 0) {
            handle_fw_apply();
            return;
        }
        
        /* Unknown POST path */
        http_send_not_found();
        return;
    }
    
    /* Unknown or unsupported method */
    http_send_method_not_allowed();
}


/* ============================================================================
 * STATE MANAGEMENT
 * ============================================================================ */

static void reset_server_state(void)
{
    /* Clear RX buffer and reset length */
    server_state.rx_length = 0;
    memset(server_state.rx_buffer, 0, sizeof(server_state.rx_buffer));
    
    /* Clear cached request */
    memset(&server_state.cached_request, 0, sizeof(server_state.cached_request));
    server_state.request_parsed = false;
    server_state.discard_until_close = false;
}

void http_server_reset(void)
{
    unauthorized_streak = 0U;
    if (!server_state.initialized) {
        return;
    }
    
    CSLOG("[HTTP] Server reset - clearing all buffers\r\n");
    reset_server_state();
    http_handlers_reset();
}


/* ============================================================================
 * REQUEST RECEPTION AND PROCESSING
 * ============================================================================ */

void http_server_on_receive(const uint8_t *data, int length)
{
    if (!server_state.initialized) {
        return;  /* Server not initialized */
    }
    
    if (!data || length <= 0) {
        return;  /* Invalid input */
    }
    
    if (server_state.discard_until_close) {
        return;  /* 413 sent; drop the rest until the connection closes */
    }

    /* Check for buffer overflow */
    if (server_state.rx_length + length > HTTP_RX_BUFFER_SIZE) {
        /* Istek tampona sigmiyor: istemciye 413 bildirilir ve yanittan sonra
         * baglanti kapatilir. Aksi halde istemci zaman asimina kadar bekler
         * ve kalan parcalar yeni istek gibi islenirdi. */
        CCSLOG(XCOLOR_RED, "[HTTP] Request exceeds RX buffer - 413 and close\r\n");
        reset_server_state();
        server_state.discard_until_close = true;
        http_send_error(413, "Payload Too Large");
        gsm_http_server_close_after_response();
        return;
    }
    
    /* Append data to RX buffer */
    memcpy(server_state.rx_buffer + server_state.rx_length, data, (size_t)length);
    server_state.rx_length += length;
    
    CSLOG("[HTTP] Appended %d bytes, total rx_length=%d\r\n", length, server_state.rx_length);
    
    /* Parse request only once (first time headers are complete) */
    if (!server_state.request_parsed) {
        int parse_result = http_parse_request(server_state.rx_buffer, 
                                             server_state.rx_length, 
                                             &server_state.cached_request);
        
        CSLOG("[HTTP] Parse result: %d\r\n", parse_result);
        
        if (parse_result != 0) {
            /* Request not complete yet, or parse error */
            
            /* Check if we have header end but parse failed */
            int header_end = http_find_header_end(server_state.rx_buffer, 
                                                 server_state.rx_length);
            if (header_end > 0) {
                /* Headers are complete but parsing failed - bad request */
                CCSLOG(XCOLOR_RED, "[HTTP] ERROR: Headers complete but parse failed - Bad Request\r\n");
                reset_server_state();
                server_state.discard_until_close = true;
                http_send_bad_request();
                gsm_http_server_close_after_response();
                return;
            }
            
            /* Otherwise, wait for more data */
            CSLOG("[HTTP] Headers not complete yet - waiting\r\n");
            return;
        }
        
        /* Parse successful - cache it */
        server_state.request_parsed = true;
        CSLOG("[HTTP] Request parsed and cached\r\n");
    } else {
        CSLOG("[HTTP] Using cached parsed request\r\n");
    }
    
    /* Check if request is complete (headers + body) */
    if (!http_is_request_complete(server_state.rx_buffer, 
                                  server_state.rx_length, 
                                  &server_state.cached_request)) {
        /* Wait for more body data */
        CSLOG("[HTTP] Request incomplete - waiting for more data (rx_length=%d)\r\n",
                server_state.rx_length);
        return;
    }
    
    /* Govde Content-Length'te sonlandirilir: JSON isleyicileri strlen
     * kullanir. Tamamlanmis istekte header_end + content_length <= rx_length
     * <= HTTP_RX_BUFFER_SIZE oldugundan indeks tampon icinde kalir; fazla
     * baytlar govdeye karismaz ve tam dolu tamponda okuma disari tasmaz. */
    server_state.rx_buffer[server_state.cached_request.header_end_offset +
                           server_state.cached_request.content_length] = '\0';

    /* Update body_length now that all data is received */
    if (server_state.cached_request.content_length > 0) {
        server_state.cached_request.body = server_state.rx_buffer + 
                                           server_state.cached_request.header_end_offset;
        server_state.cached_request.body_length = server_state.cached_request.content_length;
        CSLOG("[HTTP] Body pointer updated, body_length=%d\r\n",
                server_state.cached_request.body_length);
    }
    
    CSLOG("[HTTP] Request complete - processing...\r\n");
    
    /* Conditional-GET context for embedded-page responses. */
    http_response_note_request_headers(server_state.rx_buffer,
        server_state.cached_request.header_end_offset);

    /* Request is complete - route and handle it */
    route_and_handle_request(&server_state.cached_request);
    
    /* Reset state for next request */
    reset_server_state();
}

/*** end of file ***/
