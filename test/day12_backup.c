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
#include "esp_sleep.h"

#define JOB_MARKER GPIO_NUM_25
#define WINDOW_MARKER GPIO_NUM_26
#define MAX_SIZE 96
#define NUM_TRIALS 5
#define RANDOM_SEED UINT32_C(12345)
#define DIAG_GPIO GPIO_NUM_2

// day 10 stuff
#define PART_B_SIZE        64
#define PART_B_REPS        10
#define PART_B_JOBS 20
#define PART_B_PERIOD_US   INT64_C(3000000)
#define PART_B_DEADLINE_US INT64_C(2400000)

#define PART_B_WINDOW_US ((int64_t)PART_B_JOBS * PART_B_PERIOD_US)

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

static void run_part_a_trial(int round, int n, int cpu_mhz, int repetitions) 
{
    // Set up matrices outside the measurement window.
    initialize_matrices(n, TEST_MIXED_SIGN);

    // One warm-up multiplication outside timing.
    matrix_multiply(n);

    __asm__ __volatile__("" ::: "memory");

    printf(
        "TRIAL_START,round=%d,size=%d,freq=%d,R=%d\n",
        round, n, cpu_mhz, repetitions
    );
    fflush(stdout);

    // Short idle period before the job marker.
    vTaskDelay(pdMS_TO_TICKS(1000));

    // Begin active measurement.
    ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 1));

    int64_t start_us = esp_timer_get_time();

    for (int r = 0; r < repetitions; r++) {
        matrix_multiply(n);
    }

    int64_t end_us = esp_timer_get_time();

    ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));
    // End active measurement.

    __asm__ __volatile__("" ::: "memory");

    // Calculate checksum outside the measurement window.
    uint32_t checksum = calculate_checksum(n);
    benchmark_checksum = checksum;

    uint32_t expected =
        expected_checksum(n, TEST_MIXED_SIGN);

    int64_t elapsed_us = end_us - start_us;

    bool pass =
        (checksum == expected) &&
        (elapsed_us >= INT64_C(10000000));

    printf(
        "TRIAL_RESULT,round=%d,size=%d,freq=%d,"
        "R=%d,time_us=%" PRId64 ",checksum=%" PRIu32
        ",expected=%" PRIu32 ",status=%s\n",
        round, n, cpu_mhz, repetitions,
        elapsed_us, checksum, expected,
        pass ? "PASS" : "FAIL"
    );

    fflush(stdout);

    // Keep the marker LOW between trials.
    vTaskDelay(pdMS_TO_TICKS(2000));
}

static void wait_until_release_awake(int64_t release_us)
{
    while (1) {

        // Calculate time remaining until scheduled release.
        int64_t remaining_us =
            release_us - esp_timer_get_time();

        // Release time reached.
        if (remaining_us <= 0) {
            return;
        }

        // Use FreeRTOS delay when far from release.
        if (remaining_us > 2000) {

            int64_t sleep_us = remaining_us - 1000;

            TickType_t ticks =
                pdMS_TO_TICKS(sleep_us / 1000);

            if (ticks > 0) {
                vTaskDelay(ticks);
            } else {
                taskYIELD();
            }

        } else {

            // Short final busy-wait for finer timing.
            esp_rom_delay_us(
                (uint32_t)(
                    remaining_us > 100
                    ? 100
                    : remaining_us
                )
            );
        }
    }
}


static void wait_until_release_light_sleep(int64_t release_us)
{
    // Leave 20 ms for waking and final scheduling.
    const int64_t WAKE_MARGIN_US = 20000;

    int64_t remaining_us = release_us - esp_timer_get_time();

    if (remaining_us > WAKE_MARGIN_US) {

        uint64_t sleep_us = (uint64_t)(remaining_us - WAKE_MARGIN_US);

        // Configure timer-based wake-up.
        esp_err_t err = esp_sleep_enable_timer_wakeup(sleep_us);

        if (err == ESP_OK) {

            // Record timestamp before attempting Light-sleep.
            int64_t before_sleep_us = esp_timer_get_time();
            // Actually enter Light-sleep.
            err = esp_light_sleep_start();
            // Record timestamp after returning from Light-sleep.
            int64_t after_sleep_us = esp_timer_get_time();
            printf(
                "SLEEP_DIAG,requested_us=%" PRIu64
                ",elapsed_us=%" PRId64
                ",result=%s\n",
                sleep_us,
                after_sleep_us - before_sleep_us,
                esp_err_to_name(err)
            );

            if (err == ESP_OK) {

                // Check the actual wake-up source.
                esp_sleep_wakeup_cause_t cause =
                    esp_sleep_get_wakeup_cause();

                if (cause == ESP_SLEEP_WAKEUP_TIMER) {

                    printf("SLEEP_SUCCESS,wakeup=TIMER\n");

                } else {

                    printf(
                        "SLEEP_WARNING,unexpected_wakeup=%d\n",
                        (int)cause
                    );
                }

            } else {

                printf(
                    "SLEEP_ERROR,start_failed=%s\n",
                    esp_err_to_name(err)
                );
            }

        } else {

            printf(
                "SLEEP_ERROR,timer_setup_failed=%s\n",
                esp_err_to_name(err)
            );
        }
    }

    // Wait until the original absolute release time.
    wait_until_release_awake(release_us);
}

static void run_periodic_jobs(int cpu_mhz, bool use_light_sleep)
{
    set_cpu_frequency(cpu_mhz);

    // Allow frequency change to settle.
    vTaskDelay(pdMS_TO_TICKS(1000));

    // Initialize matrices outside the periodic schedule.
    initialize_matrices(PART_B_SIZE, TEST_MIXED_SIGN);

    // One warm-up multiplication outside timing.
    matrix_multiply(PART_B_SIZE);

    __asm__ __volatile__("" ::: "memory");
    
    printf("WAIT_POLICY,%s\n", use_light_sleep ? "LIGHT_SLEEP" : "AWAKE");
    printf("\nPART_B_START,freq=%d,R=%d,T_us=%" PRId64",D_us=%" PRId64 "\n", cpu_mhz, PART_B_REPS, PART_B_PERIOD_US, PART_B_DEADLINE_US);

    printf("JOB_HEADER,freq,job,scheduled_us," "start_us,finish_us,jitter_us,"
        "execution_us,response_us,deadline_us," "miss,checksum\n");

    fflush(stdout);

    // First release occurs two seconds from now.
    int64_t base_us =
        esp_timer_get_time() + INT64_C(2000000);

    int misses = 0;

    for (int job = 0; job < PART_B_JOBS; job++) {

        // Absolute release time.
        int64_t scheduled_us =
            base_us + (int64_t)job * PART_B_PERIOD_US;

        if (use_light_sleep) {
            // Explicit timer-based Light-sleep policy.
            wait_until_release_light_sleep(scheduled_us);
        } else {
            // Awake waiting without deliberate Light-sleep.
            wait_until_release_awake(scheduled_us);
        }
        // Begin the whole-window observation at job 1.
        if (job == 0) {
            ESP_ERROR_CHECK(gpio_set_level(WINDOW_MARKER, 1));
        }

        // Mark the active computation interval.
        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 1));

        int64_t start_us = esp_timer_get_time();

        for (int r = 0; r < PART_B_REPS; r++) {
            matrix_multiply(PART_B_SIZE);
        }

        int64_t finish_us = esp_timer_get_time();

        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));

        __asm__ __volatile__("" ::: "memory");

        // Scheduling metrics.
        int64_t jitter_us =
            start_us - scheduled_us;

        int64_t execution_us =
            finish_us - start_us;

        int64_t response_us =
            finish_us - scheduled_us;

        int64_t deadline_us =
            scheduled_us + PART_B_DEADLINE_US;

        bool missed = (finish_us > deadline_us);

        if (missed) {
            misses++;
        }

        // Checksum outside the active measurement window.
        uint32_t checksum = calculate_checksum(PART_B_SIZE);
        benchmark_checksum = checksum;

        if (checksum != expected_checksum(
                PART_B_SIZE, TEST_MIXED_SIGN)) {

            printf("ERROR: Checksum mismatch in job %d\n",
                   job + 1);
            abort();
        }

        printf("JOB,%d,%d,%" PRId64 ",%" PRId64 ",%" PRId64 ",%" PRId64
            ",%" PRId64 ",%" PRId64 ",%" PRId64 ",%d,%" PRIu32 "\n", cpu_mhz,
            job + 1, scheduled_us, start_us, finish_us, jitter_us,
            execution_us, response_us, deadline_us, missed ? 1 : 0, checksum
        );
    }
    // Day 12: Complete the final observation period.
    // Window spans 20 scheduled periods (60 seconds).
    int64_t window_end_us = base_us + PART_B_WINDOW_US;

    if (use_light_sleep) {
        wait_until_release_light_sleep(window_end_us);
    } else {
        wait_until_release_awake(window_end_us);
    }
    ESP_ERROR_CHECK(gpio_set_level(WINDOW_MARKER, 0));

    int64_t window_actual_end_us = esp_timer_get_time();

    printf(
        "PART_B_WINDOW,freq=%d,policy=%s,"
        "scheduled_start_us=%" PRId64 ","
        "scheduled_end_us=%" PRId64 ","
        "actual_end_us=%" PRId64 ","
        "window_us=%" PRId64 ","
        "end_lateness_us=%" PRId64 "\n",
        cpu_mhz,
        use_light_sleep ? "LIGHT_SLEEP" : "AWAKE",
        base_us,
        window_end_us,
        window_actual_end_us,
        PART_B_WINDOW_US,
        window_actual_end_us - window_end_us
    );

    printf("PART_B_SUMMARY,freq=%d,jobs=%d," "deadline_misses=%d\n",
        cpu_mhz, PART_B_JOBS, misses);
}

void app_main(void)
{
    // Allow hardware and serial monitor to initialize.
    vTaskDelay(pdMS_TO_TICKS(5000));

    // Initialize Day 4 diagnostic GPIO.
    initialize_diagnostic_gpio();

    // Initialize Day 6/7 job-boundary GPIO marker.
    gpio_config_t marker_config = {0};

    marker_config.pin_bit_mask = 1ULL << JOB_MARKER;
    marker_config.mode = GPIO_MODE_OUTPUT;
    marker_config.pull_up_en = GPIO_PULLUP_DISABLE;
    marker_config.pull_down_en = GPIO_PULLDOWN_DISABLE;
    marker_config.intr_type = GPIO_INTR_DISABLE;

    // Day 12: Whole-window measurement marker.
    ESP_ERROR_CHECK(gpio_reset_pin(WINDOW_MARKER));
    ESP_ERROR_CHECK(gpio_set_direction(WINDOW_MARKER, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_level(WINDOW_MARKER, 0));
    ESP_ERROR_CHECK(gpio_config(&marker_config));
    ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));

    printf("\nESP32 Day 10 - Part B Timing Pilot\n");
    log_memory_usage();

    // Retain Day 3 correctness validation.
    const int sizes[] = {32, 64, 96};
    bool passed = true;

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

    
    // Day 10: Test periodic scheduling at all frequencies.
    printf("\nESP32 DAY 10 - PERIODIC JOB SCHEDULER\n");

    const int frequencies[] = {80, 160, 240};

    for (size_t i = 0;
         i < sizeof(frequencies) / sizeof(frequencies[0]);
         ++i) {

        run_periodic_jobs(frequencies[i], true);

        // Separate frequency experiments.
        vTaskDelay(pdMS_TO_TICKS(3000));
    }

    printf("\nDAY 10 SCHEDULER TEST COMPLETE\n");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}