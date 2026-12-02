// Day 3: host-side reference validation for ESP32 matrix benchmark.
// Build: gcc -std=c11 -O2 -Wall -Wextra -Werror host_reference.c -o host_reference
#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include <limits.h>

#define MAX_SIZE 96
#define RANDOM_SEED UINT32_C(12345)

static int16_t A[MAX_SIZE][MAX_SIZE];
static int16_t B[MAX_SIZE][MAX_SIZE];
static int32_t C[MAX_SIZE][MAX_SIZE];
static volatile uint32_t observed_checksum;

typedef enum { TEST_IDENTITY, TEST_MIXED_SIGN } test_kind_t;

static uint32_t next_random(uint32_t *state)
{
    *state = (*state * UINT32_C(1664525)) + UINT32_C(1013904223);
    return *state;
}

static void initialize_matrices(int n, test_kind_t kind)
{
    uint32_t state = RANDOM_SEED;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            if (kind == TEST_IDENTITY) {
                A[i][j] = (int16_t)(i == j ? 1 : 0);
                B[i][j] = (int16_t)(((i * 7 + j * 11) % 17) - 8);
            } else {
                // MUST match the Day 2 ESP32 input generator exactly.
                A[i][j] = (int16_t)(next_random(&state) % 17U) - 8;
                B[i][j] = (int16_t)(next_random(&state) % 17U) - 8;
            }
            C[i][j] = 0;
        }
    }
}

// Exact same kernel and accumulator width as ESP32.
__attribute__((noinline))
static void matrix_multiply(int n)
{
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            int32_t sum = 0;
            for (int k = 0; k < n; ++k) {
                sum += (int32_t)A[i][k] * (int32_t)B[k][j];
            }
            C[i][j] = sum;
        }
    }
}

// Independent reference: compute EACH element using 64-bit accumulation.
// This also validates every element, not merely an aggregate checksum.
static int compare_all_elements(int n, test_kind_t kind)
{
    int mismatches = 0;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            int64_t expected = 0;
            for (int k = 0; k < n; ++k) {
                expected += (int64_t)A[i][k] * (int64_t)B[k][j];
            }
            if (expected < INT32_MIN || expected > INT32_MAX ||
                (int64_t)C[i][j] != expected) {
                if (mismatches < 5) {
                    printf("  FAIL element [%d][%d]: got %" PRId32
                           ", expected %" PRId64 "\n", i, j, C[i][j], expected);
                }
                ++mismatches;
            }
            if (kind == TEST_IDENTITY && C[i][j] != B[i][j]) {
                if (mismatches < 5) {
                    printf("  FAIL identity [%d][%d]: got %" PRId32
                           ", B=%" PRId16 "\n", i, j, C[i][j], B[i][j]);
                }
                ++mismatches;
            }
        }
    }
    return mismatches;
}

static uint32_t checksum_output(int n)
{
    uint32_t sum = 0;
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            sum += (uint32_t)C[i][j];
        }
    }
    return sum;
}

static int run_test(int n, test_kind_t kind)
{
    initialize_matrices(n, kind);
    __asm__ __volatile__("" ::: "memory");
    matrix_multiply(n);
    __asm__ __volatile__("" ::: "memory");
    int mismatches = compare_all_elements(n, kind);
    uint32_t checksum = checksum_output(n);
    observed_checksum = checksum; // observable sink, resists dead-code elimination
    printf("HOST,%s,%d,%s,checksum=%" PRIu32 ",elements=%d,mismatches=%d\n",
           kind == TEST_IDENTITY ? "IDENTITY" : "MIXED",
           n, mismatches == 0 ? "PASS" : "FAIL",
           checksum, n*n, mismatches);
    return mismatches != 0;
}

int main(void)
{
    const int dimensions[] = {32, 64, 96};
    int failures = 0;
    for (size_t i = 0; i < sizeof(dimensions)/sizeof(dimensions[0]); ++i) {
        failures += run_test(dimensions[i], TEST_IDENTITY);
        failures += run_test(dimensions[i], TEST_MIXED_SIGN);
    }
    puts(failures == 0 ? "DAY3 HOST: ALL TESTS PASSED" : "DAY3 HOST: FAILURES DETECTED");
    return failures ? 1 : 0;
}
