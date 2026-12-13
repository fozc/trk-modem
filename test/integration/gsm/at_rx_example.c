/*
 * at_rx_example.c
 *
 *  Created on: Dec 06, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * GSM yanitlarini ve URC satirlarini ayiran bagimsiz host ornegi.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define RESPONSE_BUFFER_SIZE 1280U
#define CRLF_LEN             2U

typedef enum
{
    AT_COMMAND_NONE,
    AT_COMMAND_TEXT,
    AT_COMMAND_SRECV,
    AT_COMMAND_CMGR,
    AT_COMMAND_SEND
} at_command_t;

typedef enum
{
    AT_RX_MORE,
    AT_RX_OK,
    AT_RX_ERROR,
    AT_RX_PROMPT,
    AT_RX_INVALID,
    AT_RX_OVERFLOW
} at_rx_result_t;

typedef struct
{
    at_command_t command;
    bool         has_sms_body;
    size_t       response_len;
    size_t       line_start;
    size_t       binary_bytes_remaining;
    uint8_t      response[RESPONSE_BUFFER_SIZE];
} at_rx_t;

typedef void (*urc_handler_t)(const char *line);

static bool is_urc(const char *line)
{
    static const char *const prefixes[] = {
        "SRING:", "NO CARRIER:", "#HTTPRING:", "#SL: ABORTED",
        "+CGEV:", "#NITZ:", "+CUSD:", "#QSS:"
    };

    for (size_t index = 0U; index < sizeof(prefixes) / sizeof(prefixes[0]); index++)
    {
        const char *prefix = prefixes[index];
        if (strncmp(line, prefix, strlen(prefix)) == 0) { return true; }
    }
    return strcmp(line, "NO CARRIER") == 0;
}

static bool parse_payload_length(const char *line, size_t capacity, size_t *payload_len)
{
    const char *comma = strchr(line, ',');
    if ((comma == NULL) || (comma[1] == '\0')) { return false; }

    size_t length = 0U;
    for (const char *digit = comma + 1; *digit != '\0'; digit++)
    {
        if ((*digit < '0') || (*digit > '9')) { return false; }
        length = (length * 10U) + (size_t)(*digit - '0');
        if (length > capacity) { return false; }
    }

    *payload_len = length;
    return true;
}

static at_rx_result_t process_line(at_rx_t *rx, urc_handler_t handle_urc)
{
    static const char srecv_prefix[] = "#SRECV:";
    static const char cmgr_prefix[]  = "+CMGR:";
    const size_t      line_end      = rx->response_len - CRLF_LEN;
    const char       *line          = (const char *)&rx->response[rx->line_start];

    if (memchr(line, '\0', line_end - rx->line_start) != NULL) { return AT_RX_INVALID; }

    rx->response[line_end] = '\0';
    if (!rx->has_sms_body && is_urc(line))
    {
        handle_urc(line);
        rx->response_len = rx->line_start;
        rx->response[rx->response_len] = '\0';
        return AT_RX_MORE;
    }

    at_rx_result_t result = AT_RX_MORE;
    if (rx->command == AT_COMMAND_NONE) {
        rx->response_len = 0U;
    }
    else if (strcmp(line, "OK") == 0) {
        result = AT_RX_OK;
    }
    else if ((strcmp(line, "ERROR") == 0) ||
             (strncmp(line, "+CME ERROR:", sizeof("+CME ERROR:") - 1U) == 0) ||
             (strncmp(line, "+CMS ERROR:", sizeof("+CMS ERROR:") - 1U) == 0)) {
        result = AT_RX_ERROR;
    }
    else if ((rx->command == AT_COMMAND_SRECV) &&
             (strncmp(line, srecv_prefix, sizeof(srecv_prefix) - 1U) == 0))
    {
        const size_t capacity = sizeof(rx->response) - 1U - rx->response_len;
        if (parse_payload_length(line, capacity, &rx->binary_bytes_remaining)) {
            /* Ayni yanitta ikinci bir baslikla payload okumaya baslama. */
            rx->command = AT_COMMAND_TEXT;
        }
        else {
            result = AT_RX_INVALID;
        }
    }
    else if ((rx->command == AT_COMMAND_CMGR) &&
             (strncmp(line, cmgr_prefix, sizeof(cmgr_prefix) - 1U) == 0)) {
        rx->has_sms_body = true;
    }
    else {
        /* Diger metin satirlari yanitta kalir. */
    }

    rx->response[line_end] = '\r';
    rx->response[rx->response_len] = '\0';
    rx->line_start = rx->response_len;
    return result;
}

/* AT_RX_MORE disindaki sonuclarda cagiran, bu yaniti okumayi bitirir. */
static at_rx_result_t receive_byte(at_rx_t *rx, uint8_t byte, urc_handler_t handle_urc)
{
    static const char prompt[]   = "> ";
    const size_t      prompt_len = sizeof(prompt) - 1U;

    if (rx->response_len == sizeof(rx->response) - 1U) { return AT_RX_OVERFLOW; }

    rx->response[rx->response_len] = byte;
    rx->response_len++;
    rx->response[rx->response_len] = '\0';

    if (rx->binary_bytes_remaining != 0U)
    {
        rx->binary_bytes_remaining--;
        if (rx->binary_bytes_remaining == 0U) { rx->line_start = rx->response_len; }
        return AT_RX_MORE;
    }

    const size_t   line_len = rx->response_len - rx->line_start;
    const uint8_t *line     = &rx->response[rx->line_start];
    if ((rx->command == AT_COMMAND_SEND) && (line_len == prompt_len) &&
        (memcmp(line, prompt, prompt_len) == 0)) { return AT_RX_PROMPT; }

    if ((line_len >= CRLF_LEN) && (byte == '\n') && (line[line_len - CRLF_LEN] == '\r')) {
        return process_line(rx, handle_urc);
    }

    return AT_RX_MORE;
}

/* Host ornegi icin URC callback'i. */
static const char *const expected_urcs[] = {"SRING: 3,6", "NO CARRIER: 3"};
static size_t urc_count;
static bool urc_mismatch;

static void check_urc(const char *line)
{
    if ((urc_count >= sizeof(expected_urcs) / sizeof(expected_urcs[0])) ||
        (strcmp(line, expected_urcs[urc_count]) != 0)) { urc_mismatch = true; }
    urc_count++;
}

int main(void)
{
    static const char stream[] = "\r\n#SRECV: 3,16\r\n\r\nOK\r\nSRING: 3\r\n"
                                 "\r\nSRING: 3,6\r\nOK\r\n"
                                 "\r\nNO CARRIER: 3\r\n";
    static const char response[] = "\r\n#SRECV: 3,16\r\n\r\nOK\r\nSRING: 3\r\n\r\nOK\r\n";
    at_rx_t        rx            = {.command = AT_COMMAND_SRECV};
    at_rx_result_t result        = AT_RX_MORE;
    size_t         index         = 0U;

    while ((index < sizeof(stream) - 1U) && (result == AT_RX_MORE))
    {
        result = receive_byte(&rx, (uint8_t)stream[index], check_urc);
        index++;
    }

    if ((result != AT_RX_OK) || (urc_count != 1U) ||
        (rx.response_len != sizeof(response) - 1U) ||
        (memcmp(rx.response, response, sizeof(response) - 1U) != 0)) { return EXIT_FAILURE; }

    /* Komut sonucu teslim edildikten sonra, kalan baytlar islenebilir. */
    rx = (at_rx_t){.command = AT_COMMAND_NONE};
    for (; index < sizeof(stream) - 1U; index++)
    {
        if (receive_byte(&rx, (uint8_t)stream[index], check_urc) != AT_RX_MORE) { return EXIT_FAILURE; }
    }

    if ((urc_count != sizeof(expected_urcs) / sizeof(expected_urcs[0])) || urc_mismatch) { return EXIT_FAILURE; }
    return EXIT_SUCCESS;
}

/*** end of file ***/

