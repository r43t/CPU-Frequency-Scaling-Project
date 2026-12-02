#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include <stddef.h>
#include <limits.h>
#include <stdbool.h>
#include <string.h>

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
#include "nvs_flash.h"
#include "nvs.h"

// Set to 1 for the short USB-connected classroom demonstration.
// Set to 0 to restore the original Day 12 experiment after class.
#define CLASSROOM_DEMO 1

#define JOB_MARKER GPIO_NUM_25
#define WINDOW_MARKER GPIO_NUM_26
#define MAX_SIZE 96
#define NUM_TRIALS 5
#define RANDOM_SEED UINT32_C(12345)
#define DIAG_GPIO GPIO_NUM_2

// DAY 12 stuff
#define PART_B_SIZE        64
#define PART_B_REPS        10
#define PART_B_JOBS 20
#define PART_B_STATE_NOT_STARTED 0
#define PART_B_STATE_RUNNING     1
#define PART_B_STATE_COMPLETE    2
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

static uint32_t sleep_success_count = 0;
static uint32_t sleep_error_count = 0;
static uint32_t wake_failure_count = 0;

static void wait_until_release_light_sleep(int64_t release_us)
{
    // Wake 20 ms before the scheduled job release.
    const int64_t WAKE_MARGIN_US = 20000;

    int64_t remaining_us =
        release_us - esp_timer_get_time();

    if (remaining_us > WAKE_MARGIN_US) {

        uint64_t sleep_us =
            (uint64_t)(remaining_us - WAKE_MARGIN_US);

        // Configure timer-based wake-up.
        esp_err_t err =
            esp_sleep_enable_timer_wakeup(sleep_us);

        if (err == ESP_OK) {

            // Explicitly enter Light-sleep.
            err = esp_light_sleep_start();

            if (err == ESP_OK) {

                esp_sleep_wakeup_cause_t cause =
                    esp_sleep_get_wakeup_cause();

                if (cause == ESP_SLEEP_WAKEUP_TIMER) {
                    sleep_success_count++;
                } else {
                    wake_failure_count++;
                }

            } else {
                sleep_error_count++;
            }

        } else {
            sleep_error_count++;
        }
    }

    // Finish waiting until the absolute release time.
    wait_until_release_awake(release_us);
}

typedef struct {
    uint32_t record_version;
    uint32_t trial_number;
    uint32_t cpu_mhz;
    uint32_t use_light_sleep;
    uint32_t jobs_completed;
    uint32_t checksum_failures;
    uint32_t deadline_misses;
    uint32_t sleep_successes;
    uint32_t sleep_errors;
    uint32_t wake_failures;
    uint32_t expected_checksum;
    int64_t scheduled_window_us;
    int64_t actual_window_us;
    int64_t maximum_response_us;
    int64_t maximum_start_lateness_us;
} part_b_diagnostic_t;

static esp_err_t save_part_b_diagnostic(const part_b_diagnostic_t *record)
{
    if (record == NULL ||
        record->trial_number < 1 ||
        record->trial_number > 18) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        "part_b",
        NVS_READWRITE,
        &handle
    );

    if (err != ESP_OK) {
        return err;
    }

    // Unique key for each of the 18 trials.
    char key[16];

    snprintf(
        key,
        sizeof(key),
        "trial_%02" PRIu32,
        record->trial_number
    );

    // Store the complete diagnostic record.
    err = nvs_set_blob(
        handle,
        key,
        record,
        sizeof(*record)
    );

    if (err == ESP_OK) {
        // Commit the record to flash.
        err = nvs_commit(handle);
    }

    nvs_close(handle);

    return err;
}

static esp_err_t read_part_b_diagnostic(uint32_t trial_number, part_b_diagnostic_t *record)
{
    if (record == NULL ||
        trial_number < 1 ||
        trial_number > 18) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        "part_b",
        NVS_READONLY,
        &handle
    );

    if (err != ESP_OK) {
        return err;
    }

    // Construct the same key used during saving.
    char key[16];

    snprintf(
        key,
        sizeof(key),
        "trial_%02" PRIu32,
        trial_number
    );

    size_t required_size = sizeof(*record);

    // Retrieve the complete diagnostic structure.
    err = nvs_get_blob(
        handle,
        key,
        record,
        &required_size
    );

    nvs_close(handle);

    if (err != ESP_OK) {
        return err;
    }

    // Reject incompatible or incorrectly sized records.
    if (required_size != sizeof(*record)) {
        return ESP_ERR_INVALID_SIZE;
    }

    if (record->record_version != 1 ||
        record->trial_number != trial_number) {
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}

static void print_part_b_diagnostics(void)
{
    printf("\n=== PART B SAVED DIAGNOSTICS ===\n");

    uint32_t records_found = 0;
    uint32_t records_missing = 0;
    uint32_t invalid_trials = 0;

    for (uint32_t trial = 1; trial <= 18; trial++) {

        part_b_diagnostic_t record = {0};

        esp_err_t err =
            read_part_b_diagnostic(trial, &record);

        if (err != ESP_OK) {
            printf(
                "NVS_RECORD_ERROR,trial=%" PRIu32
                ",error=%s\n",
                trial,
                esp_err_to_name(err)
            );

            records_missing++;
            continue;
        }

        records_found++;

        // Check whether the saved trial was valid.
        bool valid =
            record.jobs_completed == PART_B_JOBS &&
            record.checksum_failures == 0 &&
            record.deadline_misses == 0 &&
            record.sleep_errors == 0 &&
            record.wake_failures == 0 &&
            record.scheduled_window_us == PART_B_WINDOW_US;

        if (record.use_light_sleep) {
            valid = valid &&
                record.sleep_successes == 21;
        } else {
            valid = valid &&
                record.sleep_successes == 0;
        }

        if (!valid) {
            invalid_trials++;
        }

        printf(
            "NVS_TRIAL,"
            "trial=%" PRIu32 ","
            "freq=%" PRIu32 ","
            "policy=%s,"
            "jobs=%" PRIu32 ","
            "checksum_failures=%" PRIu32 ","
            "deadline_misses=%" PRIu32 ","
            "sleep_successes=%" PRIu32 ","
            "sleep_errors=%" PRIu32 ","
            "wake_failures=%" PRIu32 ","
            "actual_window_us=%" PRId64 ","
            "max_response_us=%" PRId64 ","
            "max_lateness_us=%" PRId64 ","
            "valid=%d\n",
            record.trial_number,
            record.cpu_mhz,
            record.use_light_sleep
                ? "LIGHT_SLEEP" : "AWAKE",
            record.jobs_completed,
            record.checksum_failures,
            record.deadline_misses,
            record.sleep_successes,
            record.sleep_errors,
            record.wake_failures,
            record.actual_window_us,
            record.maximum_response_us,
            record.maximum_start_lateness_us,
            valid ? 1 : 0
        );
    }

    printf(
        "NVS_REPORT_SUMMARY,"
        "found=%" PRIu32 ","
        "missing=%" PRIu32 ","
        "invalid=%" PRIu32 "\n",
        records_found,
        records_missing,
        invalid_trials
    );

    printf("=== END PART B DIAGNOSTICS ===\n");
}

static esp_err_t get_part_b_state(uint8_t *state)
{
    if (state == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        "part_b",
        NVS_READONLY,
        &handle
    );

    // Namespace does not exist before the first run.
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        *state = PART_B_STATE_NOT_STARTED;
        return ESP_OK;
    }

    if (err != ESP_OK) {
        return err;
    }

    err = nvs_get_u8(handle, "run_state", state);

    nvs_close(handle);

    // Key does not exist before the first run.
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        *state = PART_B_STATE_NOT_STARTED;
        return ESP_OK;
    }

    return err;
}

static esp_err_t set_part_b_state(uint8_t state)
{
    if (state > PART_B_STATE_COMPLETE) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        "part_b",
        NVS_READWRITE,
        &handle
    );

    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_u8(handle, "run_state", state);

    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }

    nvs_close(handle);

    return err;
}

static void run_periodic_jobs(int cpu_mhz, bool use_light_sleep, int trial_number)
{
    // Store job results until the observation window ends.
    typedef struct {
        int64_t scheduled_us;
        int64_t start_us;
        int64_t finish_us;
        uint32_t checksum;
        bool missed;
    } part_b_job_record_t;

    part_b_job_record_t records[PART_B_JOBS];
    // Reset sleep diagnostics for this experiment.
    sleep_success_count = 0;
    sleep_error_count = 0;
    wake_failure_count = 0;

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
    uint32_t jobs_completed = 0;
    uint32_t checksum_failures = 0;
    int64_t maximum_response_us = 0;
    int64_t maximum_start_lateness_us = 0;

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
        int64_t jitter_us = start_us - scheduled_us;
        int64_t execution_us = finish_us - start_us;
        int64_t response_us = finish_us - scheduled_us;
        int64_t deadline_us = scheduled_us + PART_B_DEADLINE_US;
        bool missed = (finish_us > deadline_us);

        if (missed) {
            misses++;
        }
        // Track worst-case timing statistics.
        if (response_us > maximum_response_us) {
            maximum_response_us = response_us;
        }
        if (jitter_us > maximum_start_lateness_us) {
            maximum_start_lateness_us = jitter_us;
        }
        jobs_completed++;

        // Checksum outside the active measurement window.
        uint32_t checksum = calculate_checksum(PART_B_SIZE);
        benchmark_checksum = checksum;

        if (checksum != expected_checksum(PART_B_SIZE, TEST_MIXED_SIGN)) {
            // Record failure without printing during measurement.
            checksum_failures++;
        }
        // Buffer this job's results instead of printing now.
        records[job].scheduled_us = scheduled_us;
        records[job].start_us = start_us;
        records[job].finish_us = finish_us;
        records[job].checksum = checksum;
        records[job].missed = missed;
    }
    // Day 12: Complete the final observation period.
    // Window spans 20 scheduled periods (60 seconds).
    int64_t window_end_us = base_us + PART_B_WINDOW_US;

    if (use_light_sleep) {
        wait_until_release_light_sleep(window_end_us);
    } else {
        wait_until_release_awake(window_end_us);
    }
    
    // End the complete 60-second observation window.
    ESP_ERROR_CHECK(gpio_set_level(WINDOW_MARKER, 0));

    // Record actual end immediately after lowering GPIO26.
    int64_t window_actual_end_us = esp_timer_get_time();

    // Build the trial diagnostic record in RAM.
    part_b_diagnostic_t diagnostic = {0};
    diagnostic.record_version = 1;
    diagnostic.trial_number = (uint32_t)trial_number;
    diagnostic.cpu_mhz = (uint32_t)cpu_mhz;
    diagnostic.use_light_sleep = use_light_sleep ? 1U : 0U;
    diagnostic.jobs_completed = jobs_completed;
    diagnostic.checksum_failures = checksum_failures;
    diagnostic.deadline_misses = (uint32_t)misses;
    diagnostic.sleep_successes = sleep_success_count;
    diagnostic.sleep_errors = sleep_error_count;
    diagnostic.wake_failures = wake_failure_count;
    diagnostic.expected_checksum = expected_checksum(PART_B_SIZE, TEST_MIXED_SIGN);
    diagnostic.scheduled_window_us = PART_B_WINDOW_US;
    diagnostic.actual_window_us = window_actual_end_us - base_us;
    diagnostic.maximum_response_us = maximum_response_us;
    diagnostic.maximum_start_lateness_us = maximum_start_lateness_us;

    // Save diagnostics after the observation window.
    // GPIO26 must already be LOW at this point.
    esp_err_t save_err = save_part_b_diagnostic(&diagnostic);

    if (save_err != ESP_OK) {
        printf(
            "PART_B_NVS_ERROR,trial=%d,error=%s\n",
            trial_number,
            esp_err_to_name(save_err)
        );

        // Stop rather than continue with missing records.
        abort();
    }

    // Day 12: Read back the saved diagnostic record.
    // This runs after GPIO26 has been set LOW.
    part_b_diagnostic_t verified_record = {0};

    esp_err_t read_err = read_part_b_diagnostic(
        (uint32_t)trial_number,
        &verified_record
    );

    if (read_err != ESP_OK) {
        printf(
            "PART_B_NVS_READ_ERROR,trial=%d,error=%s\n",
            trial_number,
            esp_err_to_name(read_err)
        );

        abort();
    }

    // Compare the retrieved record with the original.
    if (memcmp(
            &diagnostic,
            &verified_record,
            sizeof(part_b_diagnostic_t)
        ) != 0) {

        printf(
            "PART_B_NVS_MISMATCH,trial=%d\n",
            trial_number
        );

        abort();
    }

    printf("PART_B_NVS_VERIFIED,trial=%d,status=PASS\n", trial_number);

    printf(
        "PART_B_NVS_SAVED,trial=%d,freq=%d,"
        "policy=%s,jobs=%" PRIu32 ","
        "checksum_failures=%" PRIu32 ","
        "deadline_misses=%" PRIu32 "\n",
        trial_number,
        cpu_mhz,
        use_light_sleep ? "LIGHT_SLEEP" : "AWAKE",
        diagnostic.jobs_completed,
        diagnostic.checksum_failures,
        diagnostic.deadline_misses
    );
    // Print diagnostics only after the measurement window ends.
    if (use_light_sleep) {
        printf(
            "PART_B_SLEEP_SUMMARY,"
            "successful=%" PRIu32 ","
            "sleep_errors=%" PRIu32 ","
            "wake_failures=%" PRIu32 "\n",
            sleep_success_count,
            sleep_error_count,
            wake_failure_count
        );
    }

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

    // Print buffered job records after the measurement window.
    for (int job = 0; job < PART_B_JOBS; job++) {

        int64_t scheduled = records[job].scheduled_us;
        int64_t start = records[job].start_us;
        int64_t finish = records[job].finish_us;

        int64_t jitter = start - scheduled;
        int64_t execution = finish - start;
        int64_t response = finish - scheduled;
        int64_t deadline = scheduled + PART_B_DEADLINE_US;

        printf(
            "JOB,%d,%d,%" PRId64 ",%" PRId64
            ",%" PRId64 ",%" PRId64
            ",%" PRId64 ",%" PRId64
            ",%" PRId64 ",%d,%" PRIu32 "\n",
            cpu_mhz,
            job + 1,
            scheduled,
            start,
            finish,
            jitter,
            execution,
            response,
            deadline,
            records[job].missed ? 1 : 0,
            records[job].checksum
        );
    }

    printf("PART_B_SUMMARY,freq=%d,jobs=%d," "deadline_misses=%d\n",
        cpu_mhz, PART_B_JOBS, misses);
}

#if !CLASSROOM_DEMO
void app_main(void)
{
    // Allow hardware and serial monitor to initialize.
    vTaskDelay(pdMS_TO_TICKS(5000));


    // Day 12: Initialize nonvolatile diagnostic storage.
    esp_err_t nvs_err = nvs_flash_init();

    if (nvs_err != ESP_OK) {
        printf(
            "NVS_INIT_ERROR,%s\n",
            esp_err_to_name(nvs_err)
        );
        abort();
    }
    printf("NVS_INIT,OK\n");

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

    printf("\nESP32 DAY 12 - Part B Timing Pilot\n");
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

    // DAY 12: Test periodic scheduling at all frequencies.
    printf("\nESP32 DAY 12 - PERIODIC JOB SCHEDULER\n");
    
    // Day 12: Three trials for each frequency-policy combination.
    
    // Day 12: Check persistent experiment state.
    uint8_t run_state = PART_B_STATE_NOT_STARTED;

    ESP_ERROR_CHECK(get_part_b_state(&run_state));

    printf("PART_B_BOOT_STATE,%u\n", (unsigned)run_state);

    if (run_state == PART_B_STATE_COMPLETE) {

        // Experiment already completed.
        // Print saved diagnostics without repeating trials.
        printf("PART_B_ALREADY_COMPLETE\n");

        print_part_b_diagnostics();

    } else if (run_state == PART_B_STATE_RUNNING) {

        // Previous experiment was interrupted.
        // Preserve all existing trial records.
        printf("PART_B_INTERRUPTED\n");

        print_part_b_diagnostics();

    } else if (run_state == PART_B_STATE_NOT_STARTED) {
    // GPIO0 is connected to BOOT on standard ESP32 boards.
    gpio_config_t boot_config = {0};
    boot_config.pin_bit_mask = 1ULL << GPIO_NUM_0;
    boot_config.mode = GPIO_MODE_INPUT;
    boot_config.pull_up_en = GPIO_PULLUP_ENABLE;
    boot_config.pull_down_en = GPIO_PULLDOWN_DISABLE;
    boot_config.intr_type = GPIO_INTR_DISABLE;

    ESP_ERROR_CHECK(gpio_config(&boot_config));

    printf("PART_B_WAITING_FOR_BOOT_BUTTON\n");
    fflush(stdout);

    // Wait for BOOT to be pressed.
    while (gpio_get_level(GPIO_NUM_0) != 0) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    // Debounce and confirm the button press.
    vTaskDelay(pdMS_TO_TICKS(50));

    if (gpio_get_level(GPIO_NUM_0) == 0) {

        // Wait until the button is released.
        while (gpio_get_level(GPIO_NUM_0) == 0) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }

        printf("PART_B_EXPERIMENT_STARTING\n");

        // Record RUNNING before beginning trial 1.
        ESP_ERROR_CHECK(set_part_b_state(PART_B_STATE_RUNNING));

        const int frequencies[] = {80, 160, 240};
        const bool policies[] = {false, true};

        for (size_t p = 0; p < 2; p++) {

            for (size_t f = 0; f < 3; f++) {

                for (int trial = 1; trial <= 3; trial++) {

                    // Global trial number: 1 through 18.
                    int trial_number =
                        (int)(p * 9 + f * 3 + trial);

                    printf(
                        "\nPART_B_TRIAL_START,"
                        "policy=%s,freq=%d,trial=%d\n",
                        policies[p] ? "LIGHT_SLEEP" : "AWAKE",
                        frequencies[f],
                        trial
                    );

                    run_periodic_jobs(
                        frequencies[f],
                        policies[p],
                        trial_number
                    );

                    printf(
                        "PART_B_TRIAL_END,"
                        "policy=%s,freq=%d,trial=%d\n",
                        policies[p] ? "LIGHT_SLEEP" : "AWAKE",
                        frequencies[f],
                        trial
                    );

                    // Separate successive trials.
                    vTaskDelay(pdMS_TO_TICKS(3000));
                }
            }
        }

        // All 18 scheduler calls returned.
        ESP_ERROR_CHECK(
            set_part_b_state(PART_B_STATE_COMPLETE)
        );

        printf("\nPART_B_EXPERIMENT_COMPLETE\n");

        print_part_b_diagnostics();
    }
    } else {

        // Unexpected stored state: do not run.
        printf(
            "PART_B_UNKNOWN_STATE,%u\n",
            (unsigned)run_state
        );
    }

    // Never automatically repeat the experiment.
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
#endif // !CLASSROOM_DEMO

#if CLASSROOM_DEMO

#define DEMO_SIZE 64
#define DEMO_REPS 10
#define DEMO_JOBS 3
#define DEMO_PERIOD_US INT64_C(3000000)
#define DEMO_DEADLINE_US INT64_C(2400000)

typedef struct {
    int64_t execution_us;
    int64_t response_us;
    int64_t lateness_us;
    uint32_t checksum;
    bool missed_deadline;
} demo_job_t;

// A press followed by release initiates a demo; no flash state is changed.
static void demo_wait_for_boot(void)
{
    printf("\nDEMO_READY: Press and release BOOT to run.\n");
    fflush(stdout);

    // Ignore an already-held button (e.g. immediately after reset).
    while (gpio_get_level(GPIO_NUM_0) == 0) {
        vTaskDelay(pdMS_TO_TICKS(25));
    }
    while (1) {
        if (gpio_get_level(GPIO_NUM_0) == 0) {
            vTaskDelay(pdMS_TO_TICKS(40));
            if (gpio_get_level(GPIO_NUM_0) == 0) {
                while (gpio_get_level(GPIO_NUM_0) == 0) {
                    vTaskDelay(pdMS_TO_TICKS(25));
                }
                vTaskDelay(pdMS_TO_TICKS(40));
                return;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

static bool demo_frequency_scaling(void)
{
    const int frequencies[] = {80, 160, 240};
    const uint32_t expected = expected_checksum(DEMO_SIZE, TEST_MIXED_SIGN);
    int64_t durations[3] = {0};

    printf("\n=== PART A: SAME MATRIX WORKLOAD, DIFFERENT CPU CLOCKS ===\n");
    printf("Matrix: 64 x 64 | Consecutive multiplications: 10\n");
    for (int f = 0; f < 3; ++f) {
        set_cpu_frequency(frequencies[f]);
        vTaskDelay(pdMS_TO_TICKS(100));
        initialize_matrices(DEMO_SIZE, TEST_MIXED_SIGN);
        matrix_multiply(DEMO_SIZE);  // warm-up, not timed

        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 1));
        int64_t start = esp_timer_get_time();
        for (int r = 0; r < DEMO_REPS; ++r) {
            matrix_multiply(DEMO_SIZE);
        }
        int64_t end = esp_timer_get_time();
        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));

        durations[f] = end - start;
        uint32_t checksum = calculate_checksum(DEMO_SIZE);
        benchmark_checksum = checksum;
        bool pass = checksum == expected;
        printf("%3d MHz | batch = %8.3f ms | checksum = %" PRIu32
               " | %s\n", frequencies[f], durations[f] / 1000.0,
               checksum, pass ? "PASS" : "FAIL");
        fflush(stdout);
        if (!pass) return false;
    }
    printf("Speedup 80 -> 160 MHz: %.3fx (ideal: 2.000x)\n",
           (double)durations[0] / durations[1]);
    printf("Speedup 80 -> 240 MHz: %.3fx (ideal: 3.000x)\n",
           (double)durations[0] / durations[2]);
    return true;
}

static bool demo_periodic_policy(bool light_sleep)
{
    demo_job_t results[DEMO_JOBS] = {0};
    sleep_success_count = 0;
    sleep_error_count = 0;
    wake_failure_count = 0;

    set_cpu_frequency(160);
    vTaskDelay(pdMS_TO_TICKS(100));
    initialize_matrices(DEMO_SIZE, TEST_MIXED_SIGN);
    matrix_multiply(DEMO_SIZE);  // warm-up

    const char *policy = light_sleep ? "LIGHT_SLEEP" : "AWAKE";
    printf("\n--- PART B: %s | 160 MHz | period=3.0 s | deadline=2.4 s ---\n", policy);
    fflush(stdout);

    int64_t base = esp_timer_get_time() + INT64_C(400000);
    for (int j = 0; j < DEMO_JOBS; ++j) {
        int64_t release = base + (int64_t)j * DEMO_PERIOD_US;
        if (light_sleep) wait_until_release_light_sleep(release);
        else wait_until_release_awake(release);

        if (j == 0) ESP_ERROR_CHECK(gpio_set_level(WINDOW_MARKER, 1));
        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 1));
        int64_t start = esp_timer_get_time();
        for (int r = 0; r < DEMO_REPS; ++r) matrix_multiply(DEMO_SIZE);
        int64_t end = esp_timer_get_time();
        ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));

        results[j].execution_us = end - start;
        results[j].response_us = end - release;
        results[j].lateness_us = start - release;
        results[j].checksum = calculate_checksum(DEMO_SIZE);
        results[j].missed_deadline = end > release + DEMO_DEADLINE_US;
        benchmark_checksum = results[j].checksum;
    }
    // Include the full final waiting interval (3 complete periods).
    int64_t final_release = base + (int64_t)DEMO_JOBS * DEMO_PERIOD_US;
    if (light_sleep) wait_until_release_light_sleep(final_release);
    else wait_until_release_awake(final_release);
    ESP_ERROR_CHECK(gpio_set_level(WINDOW_MARKER, 0));

    int failures = 0;
    int deadline_misses = 0;
    for (int j = 0; j < DEMO_JOBS; ++j) {
        bool pass = results[j].checksum == expected_checksum(DEMO_SIZE, TEST_MIXED_SIGN);
        if (!pass) failures++;
        if (results[j].missed_deadline) deadline_misses++;
        printf("Job %d | exec = %7.3f ms | response = %7.3f ms | "
               "lateness = %" PRId64 " us | checksum %s | deadline %s\n",
               j + 1, results[j].execution_us / 1000.0,
               results[j].response_us / 1000.0, results[j].lateness_us,
               pass ? "PASS" : "FAIL",
               results[j].missed_deadline ? "MISS" : "PASS");
    }
    printf("%s RESULT: jobs=%d, checksum_failures=%d, deadline_misses=%d",
           policy, DEMO_JOBS, failures, deadline_misses);
    if (light_sleep) {
        printf(", timer_wakeups=%" PRIu32 ", sleep_errors=%" PRIu32
               ", wake_failures=%" PRIu32,
               sleep_success_count, sleep_error_count, wake_failure_count);
    }
    printf("\n");
    fflush(stdout);
    return failures == 0 && deadline_misses == 0 &&
           (!light_sleep || (sleep_success_count == DEMO_JOBS + 1 &&
                              sleep_error_count == 0 && wake_failure_count == 0));
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(1200));

    // Configure measurement markers. Neither requires external wiring for USB demo.
    gpio_config_t marker = {0};
    marker.pin_bit_mask = (1ULL << JOB_MARKER) | (1ULL << WINDOW_MARKER);
    marker.mode = GPIO_MODE_OUTPUT;
    marker.pull_up_en = GPIO_PULLUP_DISABLE;
    marker.pull_down_en = GPIO_PULLDOWN_DISABLE;
    marker.intr_type = GPIO_INTR_DISABLE;
    ESP_ERROR_CHECK(gpio_config(&marker));
    ESP_ERROR_CHECK(gpio_set_level(JOB_MARKER, 0));
    ESP_ERROR_CHECK(gpio_set_level(WINDOW_MARKER, 0));

    gpio_config_t boot = {0};
    boot.pin_bit_mask = 1ULL << GPIO_NUM_0;
    boot.mode = GPIO_MODE_INPUT;
    boot.pull_up_en = GPIO_PULLUP_ENABLE;
    boot.pull_down_en = GPIO_PULLDOWN_DISABLE;
    boot.intr_type = GPIO_INTR_DISABLE;
    ESP_ERROR_CHECK(gpio_config(&boot));

    // Intentionally NO nvs_flash_init(), NVS reads, writes or erase here.
    // Previously saved official experiment results remain untouched.
    printf("\n===============================================\n");
    printf("  ESP32 CPU FREQUENCY & LIGHT-SLEEP LIVE DEMO\n");
    printf("===============================================\n");
    printf("USB SERIAL ONLY: Power numbers are NOT measured live.\n");
    printf("No NVS access; press BOOT to repeat at any time.\n");

    for (;;) {
        demo_wait_for_boot();
        bool a_ok = demo_frequency_scaling();
        bool awake_ok = false;
        bool sleep_ok = false;
        if (a_ok) {
            awake_ok = demo_periodic_policy(false);
            sleep_ok = demo_periodic_policy(true);
        }
        // These values were obtained from the separate, official INA219 data.
        printf("\n=== PREVIOUSLY MEASURED OFFLINE (NOT LIVE) ===\n");
        printf("160 MHz AWAKE:       621.832 mJ per 3-s period\n");
        printf("160 MHz LIGHT_SLEEP: 255.263 mJ per 3-s period\n");
        printf("Measured reduction: approximately 59.0%%\n");
        printf("\n=== LIVE DEMO %s ===\n",
               (a_ok && awake_ok && sleep_ok) ? "PASS" : "FAIL");
        fflush(stdout);
        // Return to a known clock frequency between demos.
        set_cpu_frequency(160);
    }
}
#endif // CLASSROOM_DEMO
