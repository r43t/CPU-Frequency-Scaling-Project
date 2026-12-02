#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include <stddef.h>
#include <limits.h>
#include <stdbool.h>

#include "esp_pm.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_clk_tree.h"
#include "esp_err.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define JOB_MARKER GPIO_NUM_25
#define MAX_SIZE 96
#define NUM_TRIALS 5
#define RANDOM_SEED UINT32_C(12345)
#define DIAG_GPIO GPIO_NUM_2

// Matrices stored in internal RAM.
DRAM_ATTR static int16_t A[MAX_SIZE][MAX_SIZE];
DRAM_ATTR static int16_t B[MAX_SIZE][MAX_SIZE];
DRAM_ATTR static int32_t C[MAX_SIZE][MAX_SIZE];

// Observable result prevents eliminating the workload.
static volatile uint32_t benchmark_checksum = 0;

typedef enum {
    TEST_IDENTITY,
    TEST_MIXED_SIGN
} test_kind_t;

// Deterministic pseudo-random generator.
static uint32_t next_random(uint32_t *state)
{
    *state = (*state * UINT32_C(1664525))
           + UINT32_C(1013904223);

    return *state;
}

// Initialize input matrices for a selected test.
static void initialize_matrices(int n, test_kind_t kind)
{
    uint32_t state = RANDOM_SEED;

    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {

            if (kind == TEST_IDENTITY) {

                A[i][j] = (int16_t)(i == j ? 1 : 0);

                B[i][j] = (int16_t)
                    (((i * 7 + j * 11) % 17) - 8);

            } else {

                // Same deterministic inputs as Day 2.
                A[i][j] = (int16_t)
                    (next_random(&state) % 17U) - 8;

                B[i][j] = (int16_t)
                    (next_random(&state) % 17U) - 8;
            }

            C[i][j] = 0;
        }
    }
}

// Original i-j-k multiplication kernel.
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

// Independently calculate each output using int64_t.
// Compare every element without allocating another matrix.
static int compare_all_elements(int n, test_kind_t kind)
{
    int mismatches = 0;

    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {

            int64_t expected = 0;

            for (int k = 0; k < n; k++) {
                expected += (int64_t)A[i][k] *
                            (int64_t)B[k][j];
            }

            if (expected < INT32_MIN ||
                expected > INT32_MAX ||
                (int64_t)C[i][j] != expected) {

                if (mismatches < 5) {
                    printf(
                        "FAIL element [%d][%d]: "
                        "got %" PRId32
                        ", expected %" PRId64 "\n",
                        i, j, C[i][j], expected
                    );
                }

                mismatches++;
            }

            // Additional identity property check.
            if (kind == TEST_IDENTITY &&
                C[i][j] != B[i][j]) {

                if (mismatches < 5) {
                    printf(
                        "FAIL identity [%d][%d]: "
                        "got %" PRId32
                        ", B=%" PRId16 "\n",
                        i, j, C[i][j], B[i][j]
                    );
                }

                mismatches++;
            }
        }
    }

    return mismatches;
}

// Unsigned checksum with defined wraparound.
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

// Expected checksums previously verified on the host.
static uint32_t expected_checksum(int n, test_kind_t kind)
{
    if (kind == TEST_IDENTITY) {
        if (n == 32) return UINT32_C(13);
        if (n == 64) return UINT32_C(2);
        if (n == 96) return UINT32_C(11);
    } else {
        if (n == 32) return UINT32_C(4294965344);
        if (n == 64) return UINT32_C(4294966838);
        if (n == 96) return UINT32_C(4294939504);
    }

    return 0;
}

// Run one complete correctness test.
static bool run_validation(int n, test_kind_t kind)
{
    initialize_matrices(n, kind);

    // Compiler memory barriers.
    __asm__ __volatile__("" ::: "memory");

    matrix_multiply(n);

    __asm__ __volatile__("" ::: "memory");

    int mismatches = compare_all_elements(n, kind);

    uint32_t checksum = calculate_checksum(n);
    benchmark_checksum = checksum;

    uint32_t expected = expected_checksum(n, kind);

    bool pass = mismatches == 0 &&
                checksum == expected;

    printf(
        "ESP32,%s,%d,%s,"
        "checksum=%" PRIu32
        ",expected=%" PRIu32
        ",elements=%d,mismatches=%d\n",

        kind == TEST_IDENTITY ? "IDENTITY" : "MIXED",
        n,
        pass ? "PASS" : "FAIL",
        checksum,
        expected,
        n * n,
        mismatches
    );

    return pass;
}

// Print static allocation and available internal RAM.
static void log_memory_usage(void)
{
    size_t a_bytes = sizeof(A);
    size_t b_bytes = sizeof(B);
    size_t c_bytes = sizeof(C);

    printf("\n=== Memory Information ===\n");

    printf("A allocation: %zu bytes\n", a_bytes);
    printf("B allocation: %zu bytes\n", b_bytes);
    printf("C allocation: %zu bytes\n", c_bytes);

    printf(
        "Total reserved matrix RAM: %zu bytes\n",
        a_bytes + b_bytes + c_bytes
    );

    printf(
        "Free internal 8-bit heap: %zu bytes\n",
        heap_caps_get_free_size(
            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT
        )
    );
}

// Original benchmark with mean, minimum and maximum.
static void run_benchmark(int n, int cpu_mhz)
{
    size_t active_bytes =
        (size_t)n * (size_t)n *
        (sizeof(int16_t) * 2 + sizeof(int32_t));

    int64_t total_us = 0;
    int64_t min_us = INT64_MAX;
    int64_t max_us = 0;

    uint32_t first_checksum = 0;

    printf(
        "\nMatrix: %d x %d | CPU: %d MHz | "
        "Active RAM: %zu bytes\n",
        n, n, cpu_mhz, active_bytes
    );

    printf("+--------+------------------+--------------+\n");
    printf("| Trial  | Time (us)        | Checksum     |\n");
    printf("+--------+------------------+--------------+\n");

    for (int trial = 1; trial <= NUM_TRIALS; trial++) {

        // Initialization outside timing.
        initialize_matrices(n, TEST_MIXED_SIGN);

        __asm__ __volatile__("" ::: "memory");

        // Day 6: mark the matrix multiplication on GPIO25.
        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 1));

        int64_t start_us = esp_timer_get_time();

        matrix_multiply(n);

        int64_t end_us = esp_timer_get_time();

        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));

        __asm__ __volatile__("" ::: "memory");

        // Checksum outside timing.
        uint32_t checksum = calculate_checksum(n);
        benchmark_checksum = checksum;

        int64_t elapsed_us = end_us - start_us;

        if (trial == 1) {
            first_checksum = checksum;
        }

        if (checksum != first_checksum ||
            checksum != expected_checksum(
                n, TEST_MIXED_SIGN)) {

            printf(
                "ERROR: Checksum mismatch "
                "in trial %d!\n", trial
            );
        }

        total_us += elapsed_us;

        if (elapsed_us < min_us) {
            min_us = elapsed_us;
        }

        if (elapsed_us > max_us) {
            max_us = elapsed_us;
        }

        printf(
            "| %-6d | %-16" PRId64
            " | %-12" PRIu32 " |\n",
            trial, elapsed_us, checksum
        );

        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    double mean_us =
        (double)total_us / NUM_TRIALS;

    printf("+--------+------------------+--------------+\n");

    printf(
        "| Mean   | %-16.2f | %-12s |\n",
        mean_us, "-"
    );

    printf(
        "| Min    | %-16" PRId64
        " | %-12s |\n",
        min_us, "-"
    );

    printf(
        "| Max    | %-16" PRId64
        " | %-12s |\n",
        max_us, "-"
    );

    printf("+--------+------------------+--------------+\n");

    printf(
        "Mean execution time: %.4f ms\n",
        mean_us / 1000.0
    );
}

static void set_cpu_frequency(int target_mhz)
{
    esp_pm_config_t config = {
        .max_freq_mhz = target_mhz,
        .min_freq_mhz = target_mhz,
        .light_sleep_enable = false
    };

    ESP_ERROR_CHECK(esp_pm_configure(&config));

    uint32_t actual_mhz =
        esp_rom_get_cpu_ticks_per_us();

    printf("CPU,FREQUENCY,target=%d,actual=%lu\n",
           target_mhz,
           (unsigned long)actual_mhz);

    if (actual_mhz != (uint32_t)target_mhz) {
        printf("ERROR: CPU frequency mismatch!\n");
        abort();
    }
}

static void initialize_diagnostic_gpio(void)
{
    ESP_ERROR_CHECK(
        gpio_set_direction(DIAG_GPIO, GPIO_MODE_OUTPUT)
    );

    ESP_ERROR_CHECK(gpio_set_level(DIAG_GPIO, 0));
}

// Day 4: measure the timestamp overhead without the multiplication.
// The GPIO transitions are outside the measured timestamps.
static void run_empty_harness(int cpu_mhz)
{
    printf("\nEmpty harness at %d MHz (microseconds):\n", cpu_mhz);

    for (int trial = 1; trial <= 20; trial++) {
        ESP_ERROR_CHECK(gpio_set_level(DIAG_GPIO, 1));
        int64_t start_us = esp_timer_get_time();
        // Intentionally no workload.
        int64_t end_us = esp_timer_get_time();
        ESP_ERROR_CHECK(gpio_set_level(DIAG_GPIO, 0));

        printf("HARNESS,%d,%d,%" PRId64 "\n",
               cpu_mhz, trial, end_us - start_us);
    }
}

static void run_pilot(int n, int cpu_mhz, int repetitions)
{
    // Initialize matrices outside the measured interval.
    initialize_matrices(n, TEST_MIXED_SIGN);
    // One warm-up multiplication, outside timing.
    matrix_multiply(n);

    __asm__ __volatile__("" ::: "memory");

    // Mark the beginning of the entire batch.
    ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 1));
    int64_t start_us = esp_timer_get_time();

    for (int r = 0; r < repetitions; r++) {
        matrix_multiply(n);
    }

    int64_t end_us = esp_timer_get_time();
    // Mark the end of the entire batch.
    ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));

    __asm__ __volatile__("" ::: "memory");

    // Checksum and printing are outside timing.
    uint32_t checksum = calculate_checksum(n);
    benchmark_checksum = checksum;
    if (checksum != expected_checksum(n, TEST_MIXED_SIGN)) {
        printf("ERROR: Pilot checksum mismatch!\n");
        abort();
    }

    int64_t elapsed_us = end_us - start_us;
    double us_per_job = (double)elapsed_us / repetitions;

    printf("PILOT,%d,%d,%d,%" PRId64 ",%.3f,%" PRIu32 "\n",
        n, cpu_mhz, repetitions, elapsed_us, us_per_job, checksum);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(5000));

    initialize_diagnostic_gpio();

    // Day 6: Initialize job-boundary GPIO marker.
    gpio_config_t marker_config = {0};

    marker_config.pin_bit_mask = 1ULL << JOB_MARKER;
    marker_config.mode = GPIO_MODE_OUTPUT;
    marker_config.pull_up_en = GPIO_PULLUP_DISABLE;
    marker_config.pull_down_en = GPIO_PULLDOWN_DISABLE;
    marker_config.intr_type = GPIO_INTR_DISABLE;

    ESP_ERROR_CHECK(gpio_config(&marker_config));
    ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));

    printf("\nESP32 Day 6 Power Measurement Logger\n");
    log_memory_usage();

    const int sizes[] = {32, 64, 96};
    bool passed = true;

    // Retain Day 3 correctness validation.
    for (size_t i = 0;
         i < sizeof(sizes) / sizeof(sizes[0]);
         ++i) {

        if (!run_validation(sizes[i], TEST_IDENTITY)) {
            passed = false;
        }

        if (!run_validation(sizes[i], TEST_MIXED_SIGN)) {
            passed = false;
        }
    }

    printf("\nCorrectness checks: %s\n",
           passed ? "ALL PASSED" : "FAILED");

    if (!passed) {
        printf("ABORTED: Validation failed.\n");

        while (1) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

    // Day 6: Use one CPU frequency initially.
    set_cpu_frequency(160);

    printf("\nStarting Day 6 measurement loop...\n");

    // Give the computer logger time to start.
    vTaskDelay(pdMS_TO_TICKS(2000));

    while (1) {

        // Start with the longest matrix workload.
        run_benchmark(96, 160);

        // Separate consecutive benchmark batches.
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}