#include <stdio.h>
#include "esp_chip_info.h"
#include "esp_idf_version.h"
#include "esp_clk_tree.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void app_main(void)
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    vTaskDelay(pdMS_TO_TICKS(5000));
    printf("\n");
    printf("================================\n");
    printf(" ESP32 Hardware Verification\n");
    printf("================================\n");

    printf("CPU cores: %d\n", chip_info.cores);
    printf("Chip revision: %d\n", chip_info.revision);
    printf("ESP-IDF version: %s\n", esp_get_idf_version());

    uint32_t cpu_freq_hz = 0;

    esp_err_t err = esp_clk_tree_src_get_freq_hz(
        SOC_MOD_CLK_CPU,
        ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED,
        &cpu_freq_hz
    );

    if (err == ESP_OK) {
        printf("CPU frequency: %lu MHz\n",
               (unsigned long)(cpu_freq_hz / 1000000UL));
    } else {
        printf("CPU frequency query failed\n");
    }

    printf("================================\n");

    while (1) {
        printf("ESP32 running successfully!\n");
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}