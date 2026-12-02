
#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include <stddef.h>

#include "esp_timer.h"
#include "esp_clk_tree.h"
#include "esp_err.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define MAX_SIZE 96
#define NUM_TRIALS 5
#define RANDOM_SEED UINT32_C(12345)

// Matrices stored in internal RAM.
DRAM_ATTR static int16_t A[MAX_SIZE][MAX_SIZE];
DRAM_ATTR static int16_t B[MAX_SIZE][MAX_SIZE];
DRAM_ATTR static int32_t C[MAX_SIZE][MAX_SIZE];

// Observable result.
static volatile uint32_t benchmark_checksum = 0;

// Deterministic pseudo-random generator.
// Unsigned arithmetic wraps predictably at 32 bits.
static uint32_t next_random(uint32_t *state)
{
    *state = (*state * UINT32_C(1664525))
           + UINT32_C(1013904223);

    return *state;
}

static void initialize_matrices(int n)
{
    // Reset seed so each trial uses identical inputs.
    uint32_t state = RANDOM_SEED;

    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {

            // Values in the range -8 to +8.
            A[i][j] = (int16_t)
                (next_random(&state) % 17U) - 8;

            B[i][j] = (int16_t)
                (next_random(&state) % 17U) - 8;

            C[i][j] = 0;
        }
    }
}

// Prevent compiler inlining of benchmark kernel.
__attribute__((noinline))
static void matrix_multiply(int n)
{
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            int32_t sum = 0;
            for (int k = 0; k < n; k++) {
                sum += (int32_t)A[i][k] *
                       (int32_t)B[k][j];
            }
            C[i][j] = sum;
        }
    }
}

static uint32_t calculate_checksum(int n)
{
    uint32_t checksum = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            checksum += (uint32_t)C[i][j];
        }
    }

    return checksum;
}

static void log_memory_usage(void)
{
    size_t a_bytes = sizeof(A);
    size_t b_bytes = sizeof(B);
    size_t c_bytes = sizeof(C);
    size_t total = a_bytes + b_bytes + c_bytes;

    printf("\n=== Memory Information ===\n");
    printf("A allocation: %zu bytes\n", a_bytes);
    printf("B allocation: %zu bytes\n", b_bytes);
    printf("C allocation: %zu bytes\n", c_bytes);
    printf("Total reserved matrix RAM: %zu bytes\n", total);
    printf("Free internal 8-bit heap: %zu bytes\n",
           heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    printf("==========================\n");
}

static void run_benchmark(int n, int cpu_mhz)
{
    size_t active_bytes =
        (size_t)n * (size_t)n *
        (sizeof(int16_t) * 2 + sizeof(int32_t));

    uint32_t reference_checksum = 0;
    int64_t total_time_us = 0;
    int64_t min_time_us = INT64_MAX;
    int64_t max_time_us = 0;

    printf("\n");
    printf("Matrix: %d x %d | CPU: %d MHz | Active RAM: %zu bytes\n",
           n, n, cpu_mhz, active_bytes);

    printf("+--------+------------------+--------------+\n");
    printf("| Trial  | Time (us)        | Checksum     |\n");
    printf("+--------+------------------+--------------+\n");

    for (int trial = 1; trial <= NUM_TRIALS; trial++) {

        // Initialization excluded from timing.
        initialize_matrices(n);

        int64_t start_us = esp_timer_get_time();

        matrix_multiply(n);

        int64_t end_us = esp_timer_get_time();

        // Checksum excluded from timing.
        uint32_t checksum = calculate_checksum(n);
        benchmark_checksum = checksum;

        int64_t elapsed_us = end_us - start_us;

        // Verify checksum consistency.
        if (trial == 1) {
            reference_checksum = checksum;
        } else if (checksum != reference_checksum) {
            printf("ERROR: Checksum mismatch in trial %d!\n",
                   trial);
        }

        // Collect timing statistics.
        total_time_us += elapsed_us;

        if (elapsed_us < min_time_us) {
            min_time_us = elapsed_us;
        }

        if (elapsed_us > max_time_us) {
            max_time_us = elapsed_us;
        }

        // Print one table row per trial.
        printf("| %-6d | %-16" PRId64 " | %-12" PRIu32 " |\n",
               trial, elapsed_us, checksum);

        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    double mean_time_us =
        (double)total_time_us / NUM_TRIALS;

    printf("+--------+------------------+--------------+\n");
    printf("| Mean   | %-16.2f | %-12s |\n",
           mean_time_us, "-");
    printf("| Min    | %-16" PRId64 " | %-12s |\n",
           min_time_us, "-");
    printf("| Max    | %-16" PRId64 " | %-12s |\n",
           max_time_us, "-");
    printf("+--------+------------------+--------------+\n");

    printf("Mean execution time: %.4f ms\n",
           mean_time_us / 1000.0);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(3000));

    uint32_t cpu_hz = 0;

    ESP_ERROR_CHECK(esp_clk_tree_src_get_freq_hz(
        SOC_MOD_CLK_CPU,
        ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED,
        &cpu_hz
    ));

    int cpu_mhz = (int)(cpu_hz / 1000000UL);

    printf("\nESP32 CPU Benchmark\n");
    printf("CPU frequency: %d MHz\n", cpu_mhz);
    printf("================================\n");

    log_memory_usage();

    run_benchmark(32, cpu_mhz);
    run_benchmark(64, cpu_mhz);
    run_benchmark(96, cpu_mhz);

    printf("\nAll benchmark trials finished.\n");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
