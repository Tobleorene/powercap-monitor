#define _GNU_SOURCE

#include "pc_core.h"
#include "pc_test.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void test_parse(void)
{
    int64_t v = 0;
    uint64_t u = 0;
    double d = 0.0;

    CHECK(pc_parse_i64("42", &v) && v == 42);
    CHECK(pc_parse_i64("-50", &v) && v == -50);
    CHECK(pc_parse_i64(" 7 \n", &v) && v == 7);
    CHECK(pc_parse_i64("0", &v) && v == 0);
    CHECK(!pc_parse_i64("", &v));
    CHECK(!pc_parse_i64("abc", &v));
    CHECK(!pc_parse_i64("12abc", &v));
    CHECK(!pc_parse_i64("0x10", &v));
    CHECK(!pc_parse_i64("999999999999999999999999", &v));
    CHECK(!pc_parse_i64(NULL, &v));
    CHECK(!pc_parse_i64("42", NULL));

    CHECK(pc_parse_u64("28000000", &u) && u == 28000000u);
    CHECK(!pc_parse_u64("-5", &u));
    CHECK(!pc_parse_u64("abc", &u));
    CHECK(!pc_parse_u64("", &u));
    CHECK(!pc_parse_u64("18446744073709551616", &u));

    CHECK(pc_parse_double("3.5", &d) && d == 3.5);
    CHECK(pc_parse_double("-0.25\n", &d) && d == -0.25);
    CHECK(!pc_parse_double("abc", &d));
    CHECK(!pc_parse_double("", &d));
}

static void test_clamp(void)
{
    CHECK_EQ_I64(pc_clamp_i64(5, 0, 10), 5);
    CHECK_EQ_I64(pc_clamp_i64(-5, 0, 10), 0);
    CHECK_EQ_I64(pc_clamp_i64(50, 0, 10), 10);
    CHECK_NEAR(pc_clamp_double(5.0, 0.0, 10.0), 5.0, 1e-9);
    CHECK_NEAR(pc_clamp_double(-1.0, 0.0, 10.0), 0.0, 1e-9);
    CHECK_NEAR(pc_clamp_double(99.0, 0.0, 10.0), 10.0, 1e-9);
}

static void test_energy(void)
{
    CHECK_NEAR(pc_energy_power_w(1000000, 3000000, 262143328850ULL, 1.0), 2.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(262143328850ULL, 1000000, 262143328850ULL, 1.0), 1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(1000000, 3000000, 262143328850ULL, 0.5), 4.0, 1e-9);
    CHECK(pc_energy_power_w(3000000, 1000000, 0, 1.0) < 0.0);
    CHECK(pc_energy_power_w(1000000, 3000000, 100, 0.0) < 0.0);
    CHECK(pc_energy_power_w(1000000, 3000000, 100, -1.0) < 0.0);
}

static void tpath(char *dst, size_t n, const char *tmp, const char *sub)
{
    if (pc_join(dst, n, tmp, sub) != 0) {
        dst[0] = '\0';
    }
}

static void test_spike_filter(void)
{
    double out = 0.0;
    CHECK(pc_gpu_filter_power(175.0, &out) && out == 175.0);
    CHECK(pc_gpu_filter_power(0.0, &out) && out == 0.0);
    CHECK(pc_gpu_filter_power(300.0, &out) && out == 300.0);
    CHECK(!pc_gpu_filter_power(590.01, &out));
    CHECK(!pc_gpu_filter_power(300.01, &out));
    CHECK(!pc_gpu_filter_power(-1.0, &out));
    CHECK(!pc_gpu_filter_power(1e9, &out));
}

static void test_state_roundtrip(const char *tmp)
{
    pc_paths p;
    memset(&p, 0, sizeof(p));
    tpath(p.sysfs_root, sizeof(p.sysfs_root), tmp, "sys");
    tpath(p.state_dir, sizeof(p.state_dir), tmp, "state");

    CHECK(pc_state_save(&p, 25000000, 150000000, 100000000, 65000000));
    int64_t limit = 0;
    int64_t pl4 = 0;
    int64_t pl1 = 0;
    int64_t pl2 = 0;
    CHECK(pc_state_load(&p, &limit, &pl4, &pl1, &pl2));
    CHECK_EQ_I64(limit, 25000000);
    CHECK_EQ_I64(pl4, 150000000);
    CHECK_EQ_I64(pl1, 100000000);
    CHECK_EQ_I64(pl2, 65000000);

    char path[PC_PATH_MAX];
    CHECK(pc_state_file(&p, path, sizeof(path)) != NULL);
    struct stat st;
    CHECK(stat(path, &st) == 0);
    CHECK((st.st_mode & 0777) == 0644);

    pc_paths p2;
    memset(&p2, 0, sizeof(p2));
    tpath(p2.sysfs_root, sizeof(p2.sysfs_root), tmp, "sys");
    tpath(p2.state_dir, sizeof(p2.state_dir), tmp, "nonexistent");
    CHECK(!pc_state_load(&p2, &limit, &pl4, &pl1, &pl2));
}

static void test_atomic_write(const char *tmp)
{
    char path[PC_PATH_MAX];
    tpath(path, sizeof(path), tmp, "atomic.txt");
    CHECK(pc_atomic_write(path, "hello\n", 0644));
    char buf[64] = "";
    CHECK(pc_read_text(path, buf, sizeof(buf)));
    CHECK(strcmp(buf, "hello") == 0);
    CHECK(pc_atomic_write(path, "world\n", 0644));
    memset(buf, 0, sizeof(buf));
    CHECK(pc_read_text(path, buf, sizeof(buf)));
    CHECK(strcmp(buf, "world") == 0);
}

static void test_empty_root_graceful(const char *tmp)
{
    pc_paths p;
    memset(&p, 0, sizeof(p));
    tpath(p.sysfs_root, sizeof(p.sysfs_root), tmp, "empty");
    tpath(p.state_dir, sizeof(p.state_dir), tmp, "state");
    mkdir(p.sysfs_root, 0755);

    pc_rapl_zone z;
    CHECK(!pc_rapl_find_package(&p, &z));
    CHECK(pc_capability_mode(&p) == PC_MODE_READONLY);
    pc_policy pols[4];
    CHECK(pc_cpu_policies(&p, pols, 4) == 0);
    pc_sensor sensors[4];
    CHECK(pc_thermal_sensors(&p, sensors, 4) == 0);
    double t = 0.0;
    CHECK(!pc_thermal_package_temp(&p, &t));
    pc_gpu gpus[4];
    CHECK(pc_gpu_discover(&p, gpus, 4) == 0);
    CHECK(pc_cpu_avg_freq_mhz(&p) == 0);
    int64_t applied = 0;
    pc_rapl_system sys2;
    memset(&sys2, 0, sizeof(sys2));
    CHECK(!pc_rapl_apply_cap(&p, &sys2, 25.0, &applied));
    CHECK(!pc_rapl_check_drift(&p, &sys2, 25000000));

    char *report = pc_diag_report(&p, "Wayland (Native)");
    if (report == NULL) {
        CHECK(report != NULL);
    } else {
        CHECK(strstr(report, "Display Backend: Wayland (Native)") != NULL);
        CHECK(strstr(report, "read-only") != NULL);
        free(report);
    }
}

int main(void)
{
    test_parse();
    test_clamp();
    test_energy();
    test_spike_filter();

    char tmp[] = "/tmp/pc_test_core_XXXXXX";
    CHECK(mkdtemp(tmp) != NULL);
    test_state_roundtrip(tmp);
    test_atomic_write(tmp);
    test_empty_root_graceful(tmp);

    return pc_report("unit-core");
}
