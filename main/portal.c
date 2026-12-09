#include "portal.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "lwip/sockets.h"

static const char *TAG = "portal";

#define DNS_PORT 53
#define DNS_MAX  1024

/* Minimal DNS responder: copies the header and the question of the request and
 * appends one A record that points at this device. */
static void dns_task(void *argument)
{
    (void)argument;

    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "cannot create the DNS socket");
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in bind_address = {
        .sin_family = AF_INET,
        .sin_port = htons(DNS_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(sock, (struct sockaddr *)&bind_address, sizeof(bind_address)) < 0) {
        ESP_LOGE(TAG, "cannot bind port %d", DNS_PORT);
        close(sock);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "every DNS name is answered with the address of this device");

    static uint8_t request[DNS_MAX];
    static uint8_t answer[DNS_MAX];

    while (true) {
        struct sockaddr_in source;
        socklen_t source_length = sizeof(source);
        const int received =
            recvfrom(sock, request, sizeof(request), 0, (struct sockaddr *)&source, &source_length);
        if (received < 12) {
            continue;
        }

        /* walk over the labels of the question name */
        size_t position = 12;
        while (position < (size_t)received && request[position] != 0) {
            if ((request[position] & 0xC0) == 0xC0) { /* compression, not expected in a query */
                position += 2;
                break;
            }
            position += (size_t)request[position] + 1;
        }
        const size_t question_end = position + 5; /* 0x00 + type (2) + class (2) */
        if (position >= (size_t)received || question_end + 16 > sizeof(answer)) {
            continue;
        }

        memcpy(answer, request, question_end);
        answer[2] = 0x81; /* response, recursion desired and available */
        answer[3] = 0x80; /* no error */
        answer[6] = 0;
        answer[7] = 1; /* one question */
        answer[8] = 0;
        answer[9] = 1; /* one answer */
        answer[10] = 0;
        answer[11] = 0; /* no authority, no additional records */

        size_t used = question_end;
        answer[used++] = 0xC0; /* name: pointer to the question */
        answer[used++] = 0x0C;
        answer[used++] = 0x00; /* type A */
        answer[used++] = 0x01;
        answer[used++] = 0x00; /* class IN */
        answer[used++] = 0x01;
        answer[used++] = 0x00; /* TTL 60 s */
        answer[used++] = 0x00;
        answer[used++] = 0x00;
        answer[used++] = 0x3C;
        answer[used++] = 0x00; /* length of the address */
        answer[used++] = 0x04;
        answer[used++] = 192;
        answer[used++] = 168;
        answer[used++] = 4;
        answer[used++] = 1;

        sendto(sock, answer, used, 0, (struct sockaddr *)&source, source_length);
    }
}

esp_err_t portal_dns_start(void)
{
    if (xTaskCreate(dns_task, "portal_dns", 4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the DNS task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
