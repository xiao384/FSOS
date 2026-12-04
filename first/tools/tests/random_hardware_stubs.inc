/* Deterministic hardware adapter for host tests only; not an entropy source. */
#define DEVFS_RANDOM_TEST 1
static unsigned test_rng_features = 3;
static unsigned test_rng_calls = 0;
static unsigned test_rng_failures = 0;
static unsigned test_rng_limit = 0xFFFFFFFFU;
static unsigned test_rng_successes = 0;
static unsigned test_rng_sources = 0;
static uint64_t test_rng_value = 0x8877665544332211ULL;
unsigned devfs_test_rng_features(void) { return test_rng_features; }
int devfs_test_rng_word(unsigned source, uint64_t* value) {
    test_rng_calls++;
    test_rng_sources |= source;
    if (test_rng_failures) { test_rng_failures--; return 0; }
    if (test_rng_successes >= test_rng_limit) return 0;
    *value = test_rng_value++;
    test_rng_successes++;
    return 1;
}
