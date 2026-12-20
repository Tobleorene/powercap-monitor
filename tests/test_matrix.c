#define _GNU_SOURCE

#include "pc_core.h"
#include "pc_test.h"

#include <ftw.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void val_line(char *v, size_t n, const char *s)
{
    pc_copy(v, n, s);
    size_t l = strlen(v);
    if (l + 2 <= n) {
        v[l] = '\n';
        v[l + 1] = '\0';
    }
}

static void cat2(char *dst, size_t n, const char *a, const char *b)
{
    size_t al = strnlen(a, n - 1);
    size_t bl = strnlen(b, n - 1 - al);
    memcpy(dst, a, al);
    memcpy(dst + al, b, bl);
    dst[al + bl] = '\0';
}

static void tpath(char *dst, size_t n, const char *tmp, const char *sub)
{
    if (pc_join(dst, n, tmp, sub) != 0) {
        dst[0] = '\0';
    }
}

static void mkdir_p(const char *path)
{
    char tmp[PC_PATH_MAX];
    pc_copy(tmp, sizeof(tmp), path);
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void mkfile_in(const char *dir, const char *file, const char *content)
{
    char path[PC_PATH_MAX];
    if (pc_join(path, sizeof(path), dir, file) != 0) {
        return;
    }
    char d[PC_PATH_MAX];
    pc_copy(d, sizeof(d), path);
    char *slash = strrchr(d, '/');
    if (slash != NULL) {
        *slash = '\0';
        mkdir_p(d);
    }
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fputs(content, f);
        fclose(f);
    }
}

static void mkfile(const char *root, const char *rel, const char *content)
{
    char path[PC_PATH_MAX];
    if (pc_join(path, sizeof(path), root, rel) != 0) {
        return;
    }
    char dir[PC_PATH_MAX];
    pc_copy(dir, sizeof(dir), path);
    char *slash = strrchr(dir, '/');
    if (slash != NULL) {
        *slash = '\0';
        mkdir_p(dir);
    }
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fputs(content, f);
        fclose(f);
    }
}

static void mklink_in(const char *dir, const char *file, const char *target)
{
    char path[PC_PATH_MAX];
    if (pc_join(path, sizeof(path), dir, file) != 0) {
        return;
    }
    char d[PC_PATH_MAX];
    pc_copy(d, sizeof(d), path);
    char *slash = strrchr(d, '/');
    if (slash != NULL) {
        *slash = '\0';
        mkdir_p(d);
    }
    unlink(path);
    if (symlink(target, path) != 0) {
        return;
    }
}

static void rapl_zone_dir(const char *root, const char *entry, char *out, size_t outsz)
{
    char pcdir[PC_PATH_MAX];
    if (pc_join(pcdir, sizeof(pcdir), root, "class/powercap") != 0) {
        out[0] = '\0';
        return;
    }
    if (pc_join(out, outsz, pcdir, entry) != 0) {
        out[0] = '\0';
    }
}

/* readdir() order is filesystem-dependent (observed: the CI runner enumerates
 * intel-rapl-mmio:0 before intel-rapl:0, local ext4 the reverse), so never
 * assume scan order in dual-zone scenarios: look the zone up by its sysfs
 * entry path instead. */
static pc_rapl_zone *zone_by_entry(pc_rapl_system *sys, const char *root, const char *entry)
{
    char dir[PC_PATH_MAX];
    rapl_zone_dir(root, entry, dir, sizeof(dir));
    if (dir[0] == '\0') {
        return NULL;
    }
    for (int i = 0; i < sys->count; i++) {
        if (strcmp(sys->zones[i].dir, dir) == 0) {
            return &sys->zones[i];
        }
    }
    return NULL;
}

static void mk_rapl_zone(const char *root, const char *entry, bool with_energy,
                         const char *pl1, const char *pl2, const char *pl4,
                         const char *min_uw, const char *max_uw)
{
    char zp[PC_PATH_MAX];
    rapl_zone_dir(root, entry, zp, sizeof(zp));
    if (zp[0] == '\0') {
        return;
    }
    char v[96];
    mkfile_in(zp, "name", "package-0\n");
    if (with_energy) {
        mkfile_in(zp, "energy_uj", "123456789000\n");
        mkfile_in(zp, "max_energy_range_uj", "262143328850\n");
    }
    mkfile_in(zp, "constraint_0_name", "long_term\n");
    val_line(v, sizeof(v), pl1);
    mkfile_in(zp, "constraint_0_power_limit_uw", v);
    mkfile_in(zp, "constraint_0_time_window_us", "28000000\n");
    val_line(v, sizeof(v), min_uw);
    mkfile_in(zp, "constraint_0_min_power_uw", v);
    val_line(v, sizeof(v), max_uw);
    mkfile_in(zp, "constraint_0_max_power_uw", v);
    mkfile_in(zp, "constraint_1_name", "short_term\n");
    val_line(v, sizeof(v), pl2);
    mkfile_in(zp, "constraint_1_power_limit_uw", v);
    mkfile_in(zp, "constraint_1_time_window_us", "2440000\n");
    mkfile_in(zp, "constraint_2_name", "peak_power\n");
    val_line(v, sizeof(v), pl4);
    mkfile_in(zp, "constraint_2_power_limit_uw", v);
}

static void build_intel(const char *root, const char *pl4_uw, const char *gpu_status,
                        const char *gpu_power_uw)
{
    mkfile(root, "class/powercap/intel-rapl:0/name", "package-0\n");
    mkfile(root, "class/powercap/intel-rapl:0/energy_uj", "123456789000\n");
    mkfile(root, "class/powercap/intel-rapl:0/max_energy_range_uj", "262143328850\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_name", "long_term\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", "45000000\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_time_window_us", "28000000\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_min_power_uw", "5000000\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_max_power_uw", "165000000\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_1_name", "short_term\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", "65000000\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_1_time_window_us", "2440000\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_2_name", "peak_power\n");
    {
        char v[64];
        val_line(v, sizeof(v), pl4_uw);
        mkfile(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", v);
    }

    mkfile(root, "devices/system/cpu/online", "0-7\n");
    mkfile(root, "devices/system/cpu/intel_pstate/no_turbo", "0\n");
    mkfile(root, "devices/system/cpu/intel_pstate/hwp_dynamic_boost", "0\n");
    mkfile(root, "devices/system/cpu/cpufreq/scaling_driver", "intel_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/affected_cpus", "0-3\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_driver", "intel_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_governor", "powersave\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_cur_freq", "3800000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_max_freq", "4500000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "4600000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/energy_performance_preference",
           "balance_performance\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/affected_cpus", "4-7\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/scaling_driver", "intel_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/scaling_governor", "powersave\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/scaling_cur_freq", "2400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/scaling_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/scaling_max_freq", "4500000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/cpuinfo_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/cpuinfo_max_freq", "4600000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy1/energy_performance_preference",
           "balance_performance\n");

    mkfile(root, "class/hwmon/hwmon0/name", "coretemp\n");
    mkfile(root, "class/hwmon/hwmon0/temp1_label", "Package id 0\n");
    mkfile(root, "class/hwmon/hwmon0/temp1_input", "72000\n");
    mkfile(root, "class/hwmon/hwmon0/temp2_label", "Core 0\n");
    mkfile(root, "class/hwmon/hwmon0/temp2_input", "70000\n");
    mkfile(root, "class/hwmon/hwmon1/name", "nvme\n");
    mkfile(root, "class/hwmon/hwmon1/temp1_input", "45000\n");
    mkfile(root, "class/hwmon/hwmon2/name", "nct6775\n");
    mkfile(root, "class/hwmon/hwmon2/fan1_input", "1500\n");

    mkfile(root, "bus/pci/devices/0000:00:02.0/vendor", "0x8086\n");
    mkfile(root, "bus/pci/devices/0000:00:02.0/class", "0x030000\n");
    mkfile(root, "bus/pci/devices/0000:01:00.0/vendor", "0x10de\n");
    mkfile(root, "bus/pci/devices/0000:01:00.0/class", "0x030000\n");
    {
        char v[64];
        val_line(v, sizeof(v), gpu_status);
        mkfile(root, "bus/pci/devices/0000:01:00.0/power/runtime_status", v);
        val_line(v, sizeof(v), gpu_power_uw);
        mkfile(root, "bus/pci/devices/0000:01:00.0/hwmon/hwmon0/power1_average", v);
    }
}

static void build_amd(const char *root)
{
    mkfile(root, "devices/system/cpu/online", "0-15\n");
    mkfile(root, "devices/system/cpu/amd_pstate/status", "active\n");
    mkfile(root, "devices/system/cpu/cpufreq/scaling_driver", "amd_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_driver", "amd_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_governor", "amd_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_cur_freq", "3500000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "5500000\n");
    mkfile(root, "class/hwmon/hwmon0/name", "k10temp\n");
    mkfile(root, "class/hwmon/hwmon0/temp1_label", "Tctl\n");
    mkfile(root, "class/hwmon/hwmon0/temp1_input", "65000\n");
    mkfile(root, "class/hwmon/hwmon1/name", "nvme\n");
    mkfile(root, "class/hwmon/hwmon1/temp1_input", "40000\n");
    mkfile(root, "bus/pci/devices/0000:03:00.0/vendor", "0x1002\n");
    mkfile(root, "bus/pci/devices/0000:03:00.0/class", "0x030000\n");
    mkfile(root, "bus/pci/devices/0000:03:00.0/power/runtime_status", "suspended\n");
}

static void build_adversarial(const char *root)
{
    mkfile(root, "class/powercap/intel-rapl:0/name", "");
    mkfile(root, "class/powercap/intel-rapl:0/energy_uj", "");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_name", "");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", "abc\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_min_power_uw", "999999\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_0_max_power_uw", "-50\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_cur_freq", "abc\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_min_freq", "");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "999999\n");
    mkfile(root, "class/hwmon/hwmon0/name", "coretemp\n");
    mkfile(root, "class/hwmon/hwmon0/temp1_input", "abc\n");
    mkfile(root, "bus/pci/devices/0000:01:00.0/vendor", "0x10de\n");
    mkfile(root, "bus/pci/devices/0000:01:00.0/class", "garbage\n");
    mkfile(root, "bus/pci/devices/0000:01:00.0/power/runtime_status", "???\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_1_name", "short_term\n");
    mkfile(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", "ok-not-a-number");
}

static void read_file_str(const char *root, const char *rel, char *buf, size_t bufsz)
{
    char path[PC_PATH_MAX];
    buf[0] = '\0';
    if (pc_join(path, sizeof(path), root, rel) == 0) {
        pc_read_text(path, buf, bufsz);
    }
}

static void test_intel_pl4_preservation(const char *tmp, const char *pl4)
{
    char root[PC_PATH_MAX];
    char sub[64];
    cat2(sub, sizeof(sub), "intel_", pl4);
    tpath(root, sizeof(root), tmp, sub);
    build_intel(root, pl4, "suspended", "590010000");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    CHECK(strcmp(z.name, "package-0") == 0);
    CHECK_EQ_I64(z.pl1_uw, 45000000);
    CHECK_EQ_I64(z.pl4_uw, strtoll(pl4, NULL, 10));
    int64_t exp_max_uw = 165000000 < strtoll(pl4, NULL, 10) ? 165000000 : strtoll(pl4, NULL, 10);
    CHECK_NEAR(pc_rapl_min_watts(&z), 5.0, 1e-9);
    CHECK_NEAR(pc_rapl_max_watts(&z), (double)exp_max_uw / 1000000.0, 1e-9);
    CHECK(pc_capability_mode(&p) == PC_MODE_FULL);

    int64_t orig_pl4 = 0;
    CHECK(pc_rapl_capture_stock_pl4(&p, &z, &orig_pl4));
    CHECK_EQ_I64(orig_pl4, strtoll(pl4, NULL, 10));

    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    int64_t applied = 0;
    CHECK(pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
    CHECK_EQ_I64(applied, 25000000);
    CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_APPLIED);
    CHECK_EQ_I64(sys.zones[0].pl1_uw, 25000000);
    CHECK_EQ_I64(sys.zones[0].pl2_uw, 25000000);

    char buf[64];
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "25000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "25000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
    {
        char expect[64];
        pc_copy(expect, sizeof(expect), pl4);
        CHECK(strcmp(buf, expect) == 0);
    }

    CHECK(pc_rapl_apply_cap(&p, &sys, 9999.0, &applied));
    CHECK_EQ_I64(applied, exp_max_uw);
    CHECK_EQ_I64(sys.zones[0].pl1_uw, exp_max_uw);
    CHECK_EQ_I64(sys.zones[0].pl2_uw, exp_max_uw);
    CHECK(pc_rapl_apply_cap(&p, &sys, 0.5, &applied));
    CHECK_EQ_I64(applied, 5000000);
    CHECK_EQ_I64(sys.zones[0].pl1_uw, 5000000);
    CHECK_EQ_I64(sys.zones[0].pl2_uw, 5000000);

    CHECK(pc_state_save(&p, applied, orig_pl4, 100000000, 65000000));
    int64_t l = 0, q = 0, s1 = 0, s2 = 0;
    CHECK(pc_state_load(&p, &l, &q, &s1, &s2));
    CHECK_EQ_I64(q, orig_pl4);
    CHECK_EQ_I64(s1, 100000000);
    CHECK_EQ_I64(s2, 65000000);
}

static void test_d3cold_guard(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "d3");
    build_intel(root, "150000000", "suspended", "590010000");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_gpu gpus[4];
    int ng = pc_gpu_discover(&p, gpus, 4);
    CHECK_EQ_I64(ng, 1);
    CHECK(gpus[0].vendor == PC_GPU_VENDOR_NVIDIA);
    CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) != PC_GPU_POWER_D3COLD);
    mkfile(root, "bus/pci/devices/0000:01:00.0/power/state", "D3cold\n");
    CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) == PC_GPU_POWER_D3COLD);

    double w = -1.0;
    CHECK(pc_gpu_read_power(&p, &gpus[0], &w) == PC_GPU_POWER_D3COLD);

    mkfile(root, "bus/pci/devices/0000:01:00.0/power/runtime_status", "active\n");
    CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) == PC_GPU_POWER_OK);
    CHECK(pc_gpu_read_power(&p, &gpus[0], &w) == PC_GPU_POWER_UNAVAILABLE);

    mkfile(root, "bus/pci/devices/0000:01:00.0/hwmon/hwmon0/power1_average", "175000000\n");
    CHECK(pc_gpu_read_power(&p, &gpus[0], &w) == PC_GPU_POWER_OK);
    CHECK_NEAR(w, 175.0, 1e-9);

    mkfile(root, "bus/pci/devices/0000:01:00.0/hwmon/hwmon0/power1_average", "590010000\n");
    CHECK(pc_gpu_read_power(&p, &gpus[0], &w) == PC_GPU_POWER_UNAVAILABLE);
}

static void test_cpu_tuning(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "cpu");
    build_intel(root, "150000000", "suspended", "0");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_policy pols[8];
    CHECK_EQ_I64(pc_cpu_policies(&p, pols, 8), 2);
    CHECK_EQ_I64(pc_cpu_avg_freq_mhz(&p), 3100);
    CHECK_EQ_I64(pc_cpu_peak_freq_mhz(&p), 3800);

    CHECK(pc_cpu_set_no_turbo(&p, false));
    char buf[64];
    read_file_str(root, "devices/system/cpu/intel_pstate/no_turbo", buf, sizeof(buf));
    CHECK(strcmp(buf, "1") == 0);
    CHECK(pc_cpu_set_hwp_dynamic_boost(&p, true));
    read_file_str(root, "devices/system/cpu/intel_pstate/hwp_dynamic_boost", buf, sizeof(buf));
    CHECK(strcmp(buf, "1") == 0);

    CHECK(pc_cpu_set_governor(&p, "performance"));
    read_file_str(root, "devices/system/cpu/cpufreq/policy0/scaling_governor", buf, sizeof(buf));
    CHECK(strcmp(buf, "performance") == 0);
    read_file_str(root, "devices/system/cpu/cpufreq/policy1/scaling_governor", buf, sizeof(buf));
    CHECK(strcmp(buf, "performance") == 0);

    CHECK(pc_cpu_set_epp(&p, "power"));
    read_file_str(root, "devices/system/cpu/cpufreq/policy0/energy_performance_preference", buf,
                  sizeof(buf));
    CHECK(strcmp(buf, "power") == 0);

    CHECK(pc_cpu_apply_min_floor(&p, PC_MIN_FREQ_FLOOR_KHZ));
    read_file_str(root, "devices/system/cpu/cpufreq/policy0/scaling_min_freq", buf, sizeof(buf));
    CHECK(strcmp(buf, "1200000") == 0);
    CHECK(pc_cpu_apply_min_floor(&p, 100));
    read_file_str(root, "devices/system/cpu/cpufreq/policy0/scaling_min_freq", buf, sizeof(buf));
    CHECK(strcmp(buf, "400000") == 0);
}

static void test_thermal(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "therm");
    build_intel(root, "150000000", "suspended", "0");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    double t = 0.0;
    CHECK(pc_thermal_package_temp(&p, &t));
    CHECK_NEAR(t, 72.0, 1e-9);
    double n = 0.0;
    CHECK(pc_thermal_nvme_max_temp(&p, &n));
    CHECK_NEAR(n, 45.0, 1e-9);
    int64_t fans[4];
    CHECK_EQ_I64(pc_thermal_fan_rpms(&p, fans, 4), 1);
    CHECK_EQ_I64(fans[0], 1500);
}

static void test_amd_readonly(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "amd");
    build_amd(root);

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    CHECK(pc_capability_mode(&p) == PC_MODE_READONLY);
    pc_rapl_zone z;
    CHECK(!pc_rapl_find_package(&p, &z));

    double t = 0.0;
    CHECK(pc_thermal_package_temp(&p, &t));
    CHECK_NEAR(t, 65.0, 1e-9);

    pc_gpu gpus[4];
    CHECK_EQ_I64(pc_gpu_discover(&p, gpus, 4), 1);
    CHECK(gpus[0].vendor == PC_GPU_VENDOR_AMD);
    CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) != PC_GPU_POWER_D3COLD);
    mkfile(root, "bus/pci/devices/0000:03:00.0/power/state", "D3cold\n");
    CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) == PC_GPU_POWER_D3COLD);

    pc_policy pols[4];
    CHECK(pc_cpu_policies(&p, pols, 4) == 1);
    CHECK(strcmp(pols[0].driver, "amd_pstate") == 0);
}

static void test_adversarial(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "adv");
    build_adversarial(root);

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_zone z;
    CHECK(!pc_rapl_find_package(&p, &z));
    CHECK(pc_capability_mode(&p) == PC_MODE_READONLY);
    pc_policy pols[4];
    int n = pc_cpu_policies(&p, pols, 4);
    CHECK_EQ_I64(n, 1);
    CHECK_EQ_I64(pols[0].cur_khz, 0);
    pc_sensor sensors[4];
    CHECK(pc_thermal_sensors(&p, sensors, 4) == 0);
    pc_gpu gpus[4];
    CHECK(pc_gpu_discover(&p, gpus, 4) == 0);
    int64_t applied = 0;
    pc_rapl_system sys2;
    memset(&sys2, 0, sizeof(sys2));
    CHECK(!pc_rapl_apply_cap(&p, &sys2, 25.0, &applied));

    char eacces_root[PC_PATH_MAX];
    tpath(eacces_root, sizeof(eacces_root), tmp, "eacces");
    build_intel(eacces_root, "150000000", "suspended", "0");
    char prot[PC_PATH_MAX];
    (void)pc_join(prot, sizeof(prot), eacces_root,
                  "class/powercap/intel-rapl:0/constraint_0_power_limit_uw");
    CHECK(chmod(prot, 0000) == 0);
    pc_paths p2;
    memset(&p2, 0, sizeof(p2));
    pc_copy(p2.sysfs_root, sizeof(p2.sysfs_root), eacces_root);
    (void)pc_join(p2.state_dir, sizeof(p2.state_dir), eacces_root, "state");
    pc_rapl_system sys3;
    CHECK_EQ_I64(pc_rapl_scan(&p2, &sys3), 1);
    CHECK(!sys3.zones[0].writable);
    CHECK(!sys3.zones[0].is_control);
    CHECK(pc_capability_mode(&p2) == PC_MODE_READONLY);
    CHECK(!pc_rapl_apply_cap(&p2, &sys3, 25.0, &applied));
    CHECK(sys3.zones[0].verify == PC_RAPL_VERIFY_READ_ONLY);
    {
        char backend[160];
        pc_rapl_backend_summary(&sys3, backend, sizeof(backend));
        CHECK(strcmp(backend, "Firmware-Locked (Read-Only)") == 0);
    }
    chmod(prot, 0644);

    char *report = pc_diag_report(&p, "Wayland (Native)");
    CHECK(report != NULL);
    free(report);
}

static void test_env_override(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "envsys");
    build_intel(root, "180000000", "suspended", "0");
    setenv(PC_ENV_SYSFS_ROOT, root, 1);
    setenv(PC_ENV_STATE_DIR, "/tmp/pc_state_env_test", 1);
    pc_paths p;
    pc_paths_init(&p);
    CHECK(strcmp(p.sysfs_root, root) == 0);
    CHECK(strcmp(p.state_dir, "/tmp/pc_state_env_test") == 0);
    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    unsetenv(PC_ENV_SYSFS_ROOT);
    unsetenv(PC_ENV_STATE_DIR);
    pc_paths_init(&p);
    CHECK(strcmp(p.sysfs_root, PC_DEFAULT_SYSFS_ROOT) == 0);
}

static void test_dual_rapl(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "dual");
    mk_rapl_zone(root, "intel-rapl-mmio:0", false, "35000000", "35000000", "180000000",
                 "5000000", "165000000");
    mk_rapl_zone(root, "intel-rapl:0", true, "45000000", "65000000", "180000000",
                 "5000000", "165000000");
    {
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0:0", zp, sizeof(zp));
        if (zp[0] != '\0') {
            mkfile_in(zp, "name", "core\n");
        }
    }

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
    CHECK(sys.energy_idx >= 0);
    int eidx = sys.energy_idx >= 0 ? sys.energy_idx : 0;
    CHECK(strstr(sys.zones[eidx].dir, "mmio") == NULL);
    CHECK(sys.zones[eidx].has_energy);

    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    CHECK(z.has_energy);
    CHECK(z.energy_uj == 123456789000ULL);
    CHECK(strstr(z.dir, "mmio") == NULL);

    int ctrl = 0;
    for (int i = 0; i < sys.count; i++) {
        if (sys.zones[i].is_control) {
            ctrl++;
        }
    }
    CHECK_EQ_I64(ctrl, 2);

    int64_t applied = 0;
    CHECK(pc_rapl_apply_cap(&p, &sys, 65.0, &applied));
    CHECK_EQ_I64(applied, 65000000);
    for (int i = 0; i < sys.count; i++) {
        CHECK_EQ_I64(sys.zones[i].pl1_uw, 65000000);
        CHECK_EQ_I64(sys.zones[i].pl2_uw, 65000000);
    }

    char buf[64];
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "65000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "65000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "65000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_1_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "65000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "180000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_2_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "180000000") == 0);
    for (int i = 0; i < sys.count; i++) {
        CHECK(sys.zones[i].verify == PC_RAPL_VERIFY_APPLIED);
    }
    char backend[160];
    pc_rapl_backend_summary(&sys, backend, sizeof(backend));
    CHECK(strcmp(backend, "Intel RAPL (MSR + MMIO)") == 0);

    CHECK(pc_rapl_find_package(&p, &z));
    CHECK(z.has_energy);
    CHECK(z.energy_uj == 123456789000ULL);
    CHECK_NEAR(pc_energy_power_w(123456789000ULL, 123456789000ULL + 30000000ULL,
                                 262143328850ULL, 2.0), 15.0, 1e-9);
}

static void test_swapped_indices(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "swapped");
    char zp[PC_PATH_MAX];
    rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
    mkfile_in(zp, "name", "package-0\n");
    mkfile_in(zp, "energy_uj", "111000000000\n");
    mkfile_in(zp, "max_energy_range_uj", "262143328850\n");
    mkfile_in(zp, "constraint_0_name", "peak_power\n");
    mkfile_in(zp, "constraint_0_power_limit_uw", "180000000\n");
    mkfile_in(zp, "constraint_1_name", "long_term\n");
    mkfile_in(zp, "constraint_1_power_limit_uw", "45000000\n");
    mkfile_in(zp, "constraint_1_min_power_uw", "5000000\n");
    mkfile_in(zp, "constraint_1_max_power_uw", "165000000\n");
    mkfile_in(zp, "constraint_1_time_window_us", "28000000\n");
    mkfile_in(zp, "constraint_2_name", "short_term\n");
    mkfile_in(zp, "constraint_2_power_limit_uw", "65000000\n");
    mkfile_in(zp, "constraint_2_time_window_us", "2440000\n");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    CHECK_EQ_I64(sys.zones[0].idx_peak, 0);
    CHECK_EQ_I64(sys.zones[0].idx_long, 1);
    CHECK_EQ_I64(sys.zones[0].idx_short, 2);

    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    int64_t orig = 0;
    CHECK(pc_rapl_capture_stock_pl4(&p, &z, &orig));
    CHECK_EQ_I64(orig, 180000000);

    int64_t applied = 0;
    CHECK(pc_rapl_apply_cap(&p, &sys, 45.0, &applied));
    CHECK_EQ_I64(applied, 45000000);

    char buf[64];
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "180000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "45000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "45000000") == 0);
}

static void test_broken_bounds(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "broken0");
    mk_rapl_zone(root, "intel-rapl:0", true, "45000000", "65000000", "150000000",
                 "5000000", "0");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    z.stock_pl1_uw = 45000000;
    z.stock_pl2_uw = 65000000;
    int64_t mn = 0;
    int64_t mx = 0;
    CHECK(pc_rapl_bounds(&z, &mn, &mx));
    CHECK(mn < mx);
    CHECK_EQ_I64(mx, 65000000);
    CHECK_EQ_I64(mn, 5000000);
    CHECK_NEAR(pc_rapl_max_watts(&z), 65.0, 1e-9);
    CHECK_NEAR(pc_rapl_min_watts(&z), 5.0, 1e-9);
    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    sys.zones[0].stock_pl1_uw = 45000000;
    sys.zones[0].stock_pl2_uw = 65000000;
    int64_t applied = 0;
    CHECK(pc_rapl_apply_cap(&p, &sys, 9999.0, &applied));
    CHECK_EQ_I64(applied, 65000000);

    char root2[PC_PATH_MAX];
    tpath(root2, sizeof(root2), tmp, "brokenbig");
    mk_rapl_zone(root2, "intel-rapl:0", true, "45000000", "65000000", "150000000",
                 "5000000", "4096000000");
    pc_paths p2;
    memset(&p2, 0, sizeof(p2));
    pc_copy(p2.sysfs_root, sizeof(p2.sysfs_root), root2);
    (void)pc_join(p2.state_dir, sizeof(p2.state_dir), root2, "state");
    pc_rapl_zone z2;
    CHECK(pc_rapl_find_package(&p2, &z2));
    z2.stock_pl1_uw = 45000000;
    z2.stock_pl2_uw = 65000000;
    int64_t mn2 = 0;
    int64_t mx2 = 0;
    CHECK(pc_rapl_bounds(&z2, &mn2, &mx2));
    CHECK(mn2 < mx2);
    CHECK_EQ_I64(mx2, 65000000);
    CHECK_NEAR(pc_rapl_max_watts(&z2), 65.0, 1e-9);

    char root3[PC_PATH_MAX];
    tpath(root3, sizeof(root3), tmp, "brokenall");
    mk_rapl_zone(root3, "intel-rapl:0", true, "0", "0", "0", "0", "262143000000");
    pc_paths p3;
    memset(&p3, 0, sizeof(p3));
    pc_copy(p3.sysfs_root, sizeof(p3.sysfs_root), root3);
    (void)pc_join(p3.state_dir, sizeof(p3.state_dir), root3, "state");
    pc_rapl_zone z3;
    CHECK(pc_rapl_find_package(&p3, &z3));
    int64_t mn3 = 0;
    int64_t mx3 = 0;
    /* QA2-03: no sane max candidate (262143000000 > 300 W sane cap) and no stock
     * stamp => bounds are UNKNOWN; fail conservatively instead of a 150 W fallback */
    CHECK(!pc_rapl_bounds(&z3, &mn3, &mx3));
    CHECK_NEAR(pc_rapl_max_watts(&z3), 0.0, 1e-9);
    pc_rapl_system sys3;
    CHECK_EQ_I64(pc_rapl_scan(&p3, &sys3), 1);
    int64_t applied3 = 0;
    CHECK(!pc_rapl_apply_cap(&p3, &sys3, 25.0, &applied3));
    char b3[64];
    read_file_str(root3, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", b3, sizeof(b3));
    CHECK(strcmp(b3, "0") == 0);
}

static void test_firmware_lock(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "locked");
    mk_rapl_zone(root, "intel-rapl:0", true, "45000000", "65000000", "150000000",
                 "5000000", "165000000");
    {
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
        mklink_in(zp, "constraint_0_power_limit_uw", "/dev/null");
        mklink_in(zp, "constraint_1_power_limit_uw", "/dev/null");
    }

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    CHECK(sys.zones[0].is_control);
    int64_t applied = 0;
    CHECK(!pc_rapl_apply_cap(&p, &sys, 45.0, &applied));
    /* Q3-03: honest reporting — on a locked zone nothing was applied, so the
     * applied value must be 0, not the requested/clamped target */
    CHECK_EQ_I64(applied, 0);
    CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE);
    char backend[160];
    pc_rapl_backend_summary(&sys, backend, sizeof(backend));
    CHECK(strcmp(backend, "Firmware-Locked (Read-Only)") == 0);
    CHECK(strcmp(pc_rapl_verify_str(PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE), "locked-by-firmware") == 0);

    char root2[PC_PATH_MAX];
    tpath(root2, sizeof(root2), tmp, "drift");
    mk_rapl_zone(root2, "intel-rapl:0", true, "45000000", "65000000", "150000000",
                 "5000000", "165000000");
    pc_paths p2;
    memset(&p2, 0, sizeof(p2));
    pc_copy(p2.sysfs_root, sizeof(p2.sysfs_root), root2);
    (void)pc_join(p2.state_dir, sizeof(p2.state_dir), root2, "state");

    pc_rapl_system sys2;
    CHECK_EQ_I64(pc_rapl_scan(&p2, &sys2), 1);
    int64_t ap = 0;
    CHECK(pc_rapl_apply_cap(&p2, &sys2, 45.0, &ap));
    CHECK_EQ_I64(ap, 45000000);
    CHECK(!pc_rapl_check_drift(&p2, &sys2, 45000000));

    /* ±1 W read-back tolerance: 0.5 W off is within hardware power-unit quantization */
    {
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root2, "intel-rapl:0", zp, sizeof(zp));
        mkfile_in(zp, "constraint_0_power_limit_uw", "45500000\n");
        pc_rapl_system sysq;
        CHECK_EQ_I64(pc_rapl_scan(&p2, &sysq), 1);
        CHECK(!pc_rapl_check_drift(&p2, &sysq, 45000000));
        CHECK(sysq.zones[0].verify != PC_RAPL_VERIFY_DRIFT_DETECTED);
    }
    /* 2 W off exceeds the ±1 W tolerance -> drift detected */
    {
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root2, "intel-rapl:0", zp, sizeof(zp));
        mkfile_in(zp, "constraint_0_power_limit_uw", "47000000\n");
        pc_rapl_system sysd;
        CHECK_EQ_I64(pc_rapl_scan(&p2, &sysd), 1);
        CHECK(pc_rapl_check_drift(&p2, &sysd, 45000000));
        CHECK(sysd.zones[0].verify == PC_RAPL_VERIFY_DRIFT_DETECTED);
    }

    {
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root2, "intel-rapl:0", zp, sizeof(zp));
        mkfile_in(zp, "constraint_0_power_limit_uw", "35000000\n");
    }
    pc_rapl_system sys3;
    CHECK_EQ_I64(pc_rapl_scan(&p2, &sys3), 1);
    /* Q3-01: a persistent LOWER external limit (35 W < 45 W ceiling) is
     * compliant, not drift — no repeated writes, no drift flag */
    CHECK(!pc_rapl_check_drift(&p2, &sys3, 45000000));
    CHECK(sys3.zones[0].verify != PC_RAPL_VERIFY_DRIFT_DETECTED);
    CHECK(strcmp(pc_rapl_verify_str(PC_RAPL_VERIFY_DRIFT_DETECTED), "drift-detected") == 0);

    /* watchdog restore path: after re-apply the cached zone values must match sysfs,
       not the drifted pre-restore value */
    CHECK(pc_rapl_apply_cap(&p2, &sys3, 45.0, &ap));
    CHECK_EQ_I64(ap, 45000000);
    CHECK(sys3.zones[0].verify == PC_RAPL_VERIFY_APPLIED);
    CHECK_EQ_I64(sys3.zones[0].pl1_uw, 45000000);
    CHECK_EQ_I64(sys3.zones[0].pl2_uw, 45000000);
}

static void test_hetero_cores(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "het");
    mkfile(root, "devices/system/cpu/online", "0-23\n");
    mkfile(root, "devices/system/cpu/cpufreq/boost", "1\n");
    mkfile(root, "devices/system/cpu/cpufreq/scaling_driver", "intel_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_driver", "intel_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "5200000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_max_freq", "5200000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy8/scaling_driver", "intel_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy8/cpuinfo_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy8/cpuinfo_max_freq", "3800000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy8/scaling_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy8/scaling_max_freq", "3800000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy16/scaling_driver", "intel_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy16/cpuinfo_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy16/cpuinfo_max_freq", "900000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy16/scaling_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy16/scaling_max_freq", "900000\n");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_policy pols[8];
    CHECK_EQ_I64(pc_cpu_policies(&p, pols, 8), 3);
    CHECK(pc_cpu_apply_min_floor(&p, PC_MIN_FREQ_FLOOR_KHZ));
    char buf[64];
    read_file_str(root, "devices/system/cpu/cpufreq/policy0/scaling_min_freq", buf, sizeof(buf));
    CHECK(strcmp(buf, "1200000") == 0);
    read_file_str(root, "devices/system/cpu/cpufreq/policy8/scaling_min_freq", buf, sizeof(buf));
    CHECK(strcmp(buf, "1200000") == 0);
    read_file_str(root, "devices/system/cpu/cpufreq/policy16/scaling_min_freq", buf, sizeof(buf));
    CHECK(strcmp(buf, "900000") == 0);
    CHECK(pc_cpu_set_boost(&p, false));
    read_file_str(root, "devices/system/cpu/cpufreq/boost", buf, sizeof(buf));
    CHECK(strcmp(buf, "0") == 0);
    CHECK(pc_cpu_set_boost(&p, true));
    read_file_str(root, "devices/system/cpu/cpufreq/boost", buf, sizeof(buf));
    CHECK(strcmp(buf, "1") == 0);

    char root2[PC_PATH_MAX];
    tpath(root2, sizeof(root2), tmp, "percpu");
    mkfile(root2, "devices/system/cpu/cpufreq/scaling_driver", "intel_pstate\n");
    mkfile(root2, "devices/system/cpu/cpu0/cpufreq/cpuinfo_min_freq", "400000\n");
    mkfile(root2, "devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", "3400000\n");
    mkfile(root2, "devices/system/cpu/cpu0/cpufreq/scaling_min_freq", "400000\n");
    mkfile(root2, "devices/system/cpu/cpu1/cpufreq/cpuinfo_min_freq", "400000\n");
    mkfile(root2, "devices/system/cpu/cpu1/cpufreq/cpuinfo_max_freq", "900000\n");
    mkfile(root2, "devices/system/cpu/cpu1/cpufreq/scaling_min_freq", "400000\n");

    pc_paths p2;
    memset(&p2, 0, sizeof(p2));
    pc_copy(p2.sysfs_root, sizeof(p2.sysfs_root), root2);
    (void)pc_join(p2.state_dir, sizeof(p2.state_dir), root2, "state");
    pc_policy pols2[8];
    CHECK_EQ_I64(pc_cpu_policies(&p2, pols2, 8), 2);
    CHECK(pc_cpu_apply_min_floor(&p2, PC_MIN_FREQ_FLOOR_KHZ));
    read_file_str(root2, "devices/system/cpu/cpu0/cpufreq/scaling_min_freq", buf, sizeof(buf));
    CHECK(strcmp(buf, "1200000") == 0);
    read_file_str(root2, "devices/system/cpu/cpu1/cpufreq/scaling_min_freq", buf, sizeof(buf));
    CHECK(strcmp(buf, "900000") == 0);
}

static void test_amd_telemetry(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "amd2");
    {
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
        mkfile_in(zp, "name", "package-0\n");
        mkfile_in(zp, "energy_uj", "987654321000\n");
        mkfile_in(zp, "max_energy_range_uj", "262143328850\n");
    }
    mkfile(root, "devices/system/cpu/amd_pstate/status", "active\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/scaling_driver", "amd_pstate\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_min_freq", "400000\n");
    mkfile(root, "devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq", "5500000\n");
    mkfile(root, "class/hwmon/hwmon0/name", "k10temp\n");
    mkfile(root, "class/hwmon/hwmon0/temp1_label", "Tctl\n");
    mkfile(root, "class/hwmon/hwmon0/temp1_input", "68000\n");
    mkfile(root, "bus/pci/devices/0000:03:00.0/vendor", "0x1002\n");
    mkfile(root, "bus/pci/devices/0000:03:00.0/class", "0x030000\n");
    mkfile(root, "bus/pci/devices/0000:03:00.0/power/runtime_status", "suspended\n");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    CHECK(sys.energy_idx == 0);
    CHECK(sys.zones[0].has_energy);
    CHECK(!sys.zones[0].is_control);

    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    CHECK(z.has_energy);
    CHECK(z.energy_uj == 987654321000ULL);
    /* QA2-09: samples above max_energy_range_uj are invalid (counter wraps within range) */
    CHECK_NEAR(pc_energy_power_w(987654321000ULL, 987654321000ULL + 20000000ULL,
                                 262143328850ULL, 2.0), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(200000000000ULL, 200020000000ULL,
                                 262143328850ULL, 2.0), 10.0, 1e-9);

    double t = 0.0;
    CHECK(pc_thermal_package_temp(&p, &t));
    CHECK_NEAR(t, 68.0, 1e-9);

    CHECK(pc_capability_mode(&p) == PC_MODE_READONLY);
    int64_t applied = 0;
    CHECK(!pc_rapl_apply_cap(&p, &sys, 45.0, &applied));
    /* Q3-03: the AMD zone has no constraint attributes at all, so it is
     * positively telemetry-only (role), not "read-only" — it is excluded
     * from the required set and carries no verify state */
    CHECK(sys.zones[0].role == PC_ZONE_TELEMETRY_ONLY);
    CHECK(!pc_zone_required(&sys.zones[0]));
    CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_NONE);
    char backend[160];
    pc_rapl_backend_summary(&sys, backend, sizeof(backend));
    CHECK(strcmp(backend, "AMD Telemetry-Only (read-only package energy)") == 0);

    pc_gpu gpus[4];
    CHECK_EQ_I64(pc_gpu_discover(&p, gpus, 4), 1);
    CHECK(gpus[0].vendor == PC_GPU_VENDOR_AMD);
    mkfile(root, "bus/pci/devices/0000:03:00.0/power/state", "D3cold\n");
    CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) == PC_GPU_POWER_D3COLD);

    CHECK(!pc_cpu_set_no_turbo(&p, false));
    CHECK(!pc_cpu_set_hwp_dynamic_boost(&p, true));
    CHECK(!pc_cpu_set_boost(&p, true));
}

static void test_hseries_stock_bounds(const char *tmp)
{
    /* H-series Clevo: constraint_0_max_power_uw reports the 45 W base TDP,
     * but stock PL1 is 100 W and PL4 is 150 W -> MaxWatts must be >= 100 W */
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "hseries");
    char zp[PC_PATH_MAX];
    rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
    mkfile_in(zp, "name", "package-0\n");
    mkfile_in(zp, "energy_uj", "500000000000\n");
    mkfile_in(zp, "max_energy_range_uj", "262143328850\n");
    mkfile_in(zp, "constraint_0_name", "long_term\n");
    mkfile_in(zp, "constraint_0_power_limit_uw", "100000000\n");
    mkfile_in(zp, "constraint_0_time_window_us", "28000000\n");
    mkfile_in(zp, "constraint_0_min_power_uw", "15000000\n");
    mkfile_in(zp, "constraint_0_max_power_uw", "45000000\n");
    mkfile_in(zp, "constraint_1_name", "short_term\n");
    mkfile_in(zp, "constraint_1_power_limit_uw", "65000000\n");
    mkfile_in(zp, "constraint_1_max_power_uw", "65000000\n");
    mkfile_in(zp, "constraint_1_time_window_us", "2440000\n");
    mkfile_in(zp, "constraint_2_name", "peak_power\n");
    mkfile_in(zp, "constraint_2_power_limit_uw", "150000000\n");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    z.stock_pl1_uw = 100000000;
    z.stock_pl2_uw = 65000000;
    CHECK_NEAR(pc_rapl_max_watts(&z), 100.0, 1e-9);
    CHECK(pc_rapl_max_watts(&z) >= 100.0);
    int64_t mn = 0;
    int64_t mx = 0;
    CHECK(pc_rapl_bounds(&z, &mn, &mx));
    CHECK_EQ_I64(mx, 100000000);
    CHECK(mn < mx);

    /* 65 W request must NOT be clamped down to the 45 W base TDP */
    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    /* daemon merges persisted stock bounds into scanned zones (scan_with_stock) */
    sys.zones[0].stock_pl1_uw = 100000000;
    sys.zones[0].stock_pl2_uw = 65000000;
    int64_t applied = 0;
    CHECK(pc_rapl_apply_cap(&p, &sys, 65.0, &applied));
    CHECK_EQ_I64(applied, 65000000);
    CHECK_EQ_I64(sys.zones[0].pl1_uw, 65000000);
    CHECK_EQ_I64(sys.zones[0].pl2_uw, 65000000);
    char buf[64];
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "65000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "150000000") == 0);
    /* over-range request clamps to the stock ceiling (100 W), not 45 W */
    CHECK(pc_rapl_apply_cap(&p, &sys, 9999.0, &applied));
    CHECK_EQ_I64(applied, 100000000);
}

static void test_restart_persistence(const char *tmp)
{
    /* After a 25 W apply + daemon restart, sysfs PL1/PL2 read 25 W and
     * constraint_0_max_power_uw still reads 45 W, but the persisted stock
     * bounds (orig_pl1_uw=100 W) must keep MaxWatts >= 100 W */
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "restart");
    char zp[PC_PATH_MAX];
    rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
    mkfile_in(zp, "name", "package-0\n");
    mkfile_in(zp, "energy_uj", "500000000000\n");
    mkfile_in(zp, "max_energy_range_uj", "262143328850\n");
    mkfile_in(zp, "constraint_0_name", "long_term\n");
    mkfile_in(zp, "constraint_0_power_limit_uw", "25000000\n");
    mkfile_in(zp, "constraint_0_min_power_uw", "15000000\n");
    mkfile_in(zp, "constraint_0_max_power_uw", "45000000\n");
    mkfile_in(zp, "constraint_1_name", "short_term\n");
    mkfile_in(zp, "constraint_1_power_limit_uw", "25000000\n");
    mkfile_in(zp, "constraint_2_name", "peak_power\n");
    mkfile_in(zp, "constraint_2_power_limit_uw", "150000000\n");

    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    (void)pc_join(p.state_dir, sizeof(p.state_dir), root, "state");

    /* persisted stock bounds from the first boot */
    CHECK(pc_state_save(&p, 25000000, 150000000, 100000000, 65000000));

    /* without stock knowledge, bounds would shrink to 45 W */
    pc_rapl_zone z;
    CHECK(pc_rapl_find_package(&p, &z));
    CHECK_NEAR(pc_rapl_max_watts(&z), 45.0, 1e-9);

    /* daemon restores stock bounds from limit.conf into the scanned zones */
    int64_t l = 0, q = 0, s1 = 0, s2 = 0;
    CHECK(pc_state_load(&p, &l, &q, &s1, &s2));
    CHECK_EQ_I64(s1, 100000000);
    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    sys.zones[0].stock_pl1_uw = s1;
    sys.zones[0].stock_pl2_uw = s2;
    int64_t mn = 0;
    int64_t mx = 0;
    CHECK(pc_rapl_bounds(&sys.zones[0], &mn, &mx));
    CHECK_EQ_I64(mx, 100000000);
    CHECK(pc_rapl_max_watts(&sys.zones[0]) >= 100.0);
    CHECK(mn < mx);

    /* a 65 W request after restart still applies (not clamped to 45 W) */
    int64_t applied = 0;
    CHECK(pc_rapl_apply_cap(&p, &sys, 65.0, &applied));
    CHECK_EQ_I64(applied, 65000000);
    char buf[64];
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "65000000") == 0);
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "150000000") == 0);
}


static void mk_zone_named(const char *root, const char *entry, const char *n0, const char *n1,
                         const char *n2, const char *v0, const char *v1, const char *v2,
                         const char *c0max)
{
    char zp[PC_PATH_MAX];
    rapl_zone_dir(root, entry, zp, sizeof(zp));
    char v[96];
    mkfile_in(zp, "name", "package-0\n");
    mkfile_in(zp, "energy_uj", "1000\n");
    mkfile_in(zp, "max_energy_range_uj", "262143328850\n");
    if (n0 != NULL) { mkfile_in(zp, "constraint_0_name", n0); }
    val_line(v, sizeof(v), v0);
    mkfile_in(zp, "constraint_0_power_limit_uw", v);
    if (c0max != NULL) { val_line(v, sizeof(v), c0max); mkfile_in(zp, "constraint_0_max_power_uw", v); }
    if (n1 != NULL) { mkfile_in(zp, "constraint_1_name", n1); }
    val_line(v, sizeof(v), v1);
    mkfile_in(zp, "constraint_1_power_limit_uw", v);
    if (n2 != NULL) { mkfile_in(zp, "constraint_2_name", n2); }
    val_line(v, sizeof(v), v2);
    mkfile_in(zp, "constraint_2_power_limit_uw", v);
}

static void test_qa_regressions(const char *tmp)
{
    /* P0-1: reversed constraint order with hidden names must not be written
     * (fallback indices must never become control attributes) */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-nonames");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
        mkfile_in(zp, "name", "package-0\n");
        mkfile_in(zp, "energy_uj", "1000\n");
        mkfile_in(zp, "max_energy_range_uj", "262143328850\n");
        char v[96];
        val_line(v, sizeof(v), "150000000"); mkfile_in(zp, "constraint_0_power_limit_uw", v);
        val_line(v, sizeof(v), "115000000"); mkfile_in(zp, "constraint_1_power_limit_uw", v);
        val_line(v, sizeof(v), "100000000"); mkfile_in(zp, "constraint_2_power_limit_uw", v);
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        CHECK(!sys.zones[0].is_control);
        CHECK(!sys.zones[0].names_ok);
        int64_t applied = 0;
        CHECK(!pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "150000000") == 0);
    }

    /* P1-4: duplicate role names or a single writable attribute must not
     * qualify as a control zone */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-dupnames");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
        mkfile_in(zp, "constraint_3_name", "long_term\n");
        mkfile_in(zp, "constraint_3_power_limit_uw", "100000000\n");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        CHECK(!sys.zones[0].names_ok);
        CHECK(!sys.zones[0].is_control);
    }
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-lockedshort");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
        char f[PC_PATH_MAX];
        pc_join(f, sizeof(f), zp, "constraint_1_power_limit_uw");
        CHECK(chmod(f, 0444) == 0);
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        CHECK(sys.zones[0].names_ok);
        CHECK(!sys.zones[0].is_control);
        CHECK(!sys.zones[0].w_short);
        /* P0-2: a named-but-not-fully-writable zone makes the whole apply fail */
        int64_t applied = 0;
        CHECK(!pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
    }

    /* P0-2: dual zones, both fully writable -> success; one locked -> failure */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-partial");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        int64_t applied = 0;
        CHECK(pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
        CHECK_EQ_I64(applied, 25000000);
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "150000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "25000000") == 0);
        /* now lock the MMIO short attribute: apply must fail overall */
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
        char f[PC_PATH_MAX];
        pc_join(f, sizeof(f), zp, "constraint_1_power_limit_uw");
        CHECK(chmod(f, 0444) == 0);
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        CHECK(!pc_rapl_apply_cap(&p, &sys, 65.0, &applied));
    }

    /* P2-1: invalid watts rejected before any write */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-invalid");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        int64_t applied = 0;
        CHECK(!pc_rapl_apply_cap(&p, &sys, 0.0, &applied));
        CHECK(!pc_rapl_apply_cap(&p, &sys, -1.0, &applied));
        CHECK(!pc_rapl_apply_cap(&p, &sys, NAN, &applied));
        CHECK(!pc_rapl_apply_cap(&p, &sys, INFINITY, &applied));
        CHECK(!pc_rapl_apply_cap(&p, &sys, 1e300, &applied));
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
    }

    /* P1-1: differing per-zone ceilings clamp to the common interval; the
     * reported applied value equals what every zone actually got */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-interval");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "40000000", "150000000", "40000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        int64_t applied = 0;
        CHECK(pc_rapl_apply_cap(&p, &sys, 65.0, &applied));
        CHECK_EQ_I64(applied, 40000000);
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "40000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "40000000") == 0);
    }

    /* P1-1/R12: bounds must not shrink to the currently applied cap */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-noshrink");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "45000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        sys.zones[0].stock_pl1_uw = 100000000;
        sys.zones[0].stock_pl2_uw = 115000000;
        int64_t mn = 0;
        int64_t mx = 0;
        CHECK(pc_rapl_bounds(&sys.zones[0], &mn, &mx));
        CHECK_EQ_I64(mx, 115000000);
    }

    /* P2-2: non-finite interval and over-range samples rejected */
    CHECK_NEAR(pc_energy_power_w(1, 2, 3, INFINITY), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(1, 2, 3, NAN), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(0, 2000000, 1000000, 1.0), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(2000000, 0, 1000000, 1.0), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(99000000, 1000000, 100000000, 1.0), 2.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(0, 25000000, 100000000, 1.0), 25.0, 1e-9);

    /* P2-4: state file validation */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-state");
        mkdir_p(root);
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        mkdir_p(p.state_dir);
        char f[PC_PATH_MAX];
        pc_join(f, sizeof(f), p.state_dir, "limit.conf");
        mkfile(root, "state/limit.conf", "limit_uw=-1\n");
        int64_t l = 1, q = 1, s1 = 1, s2 = 1;
        CHECK(!pc_state_load(&p, &l, &q, &s1, &s2));
        mkfile(root, "state/limit.conf", "limit_uw=1\nlimit_uw=2\n");
        CHECK(!pc_state_load(&p, &l, &q, &s1, &s2));
        mkfile(root, "state/limit.conf", "foo=4\nlimit_uw=25000000\norig_pl1_uw=100000000\n");
        CHECK(pc_state_load(&p, &l, &q, &s1, &s2));
        CHECK_EQ_I64(l, 25000000);
        CHECK_EQ_I64(s1, 100000000);
        (void)f;
    }

    /* P2-3: runtime_status alone must not claim D3cold; power/state D3cold does */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-gpu");
        mkfile(root, "bus/pci/devices/0000:01:00.0/vendor", "0x10de\n");
        mkfile(root, "bus/pci/devices/0000:01:00.0/class", "0x030000\n");
        mkfile(root, "bus/pci/devices/0000:01:00.0/power/runtime_status", "suspending\n");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_gpu gpus[4];
        CHECK_EQ_I64(pc_gpu_discover(&p, gpus, 4), 1);
        CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) != PC_GPU_POWER_D3COLD);
        mkfile(root, "bus/pci/devices/0000:01:00.0/power/runtime_status", "suspended\n");
        CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) != PC_GPU_POWER_D3COLD);
        mkfile(root, "bus/pci/devices/0000:01:00.0/power/state", "D3cold\n");
        CHECK(pc_gpu_d3cold_state(&p, &gpus[0]) == PC_GPU_POWER_D3COLD);
    }

    /* P1-5: RestoreStock writes unequal stock PL1/PL2, never peak */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "qa-restore");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "115000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        CHECK(pc_rapl_restore_stock(&p, &sys, 100000000, 115000000));
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "115000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_1_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "115000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "150000000") == 0);
        CHECK(!pc_rapl_restore_stock(&p, &sys, 0, 0));
    }
}


static void test_qa2_regressions(const char *tmp)
{
    /* QA2-02: preflight — if any required zone is not fully writable, NO write
     * happens at all (a failed PL2 must not leave PL1 modified) */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q2-preflight");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
        char f[PC_PATH_MAX];
        pc_join(f, sizeof(f), zp, "constraint_1_power_limit_uw");
        CHECK(chmod(f, 0444) == 0);
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        int64_t applied = 0;
        CHECK(!pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
    }

    /* QA2-02: dual backend where one has ambiguous (duplicate) names -> not
     * required; the unambiguous backend still enforces */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q2-ambig");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
        mkfile_in(zp, "constraint_3_name", "long_term\n");
        mkfile_in(zp, "constraint_3_power_limit_uw", "100000000\n");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        const pc_rapl_zone *zmsr = zone_by_entry(&sys, root, "intel-rapl:0");
        const pc_rapl_zone *zmmio = zone_by_entry(&sys, root, "intel-rapl-mmio:0");
        CHECK(zmsr != NULL);
        CHECK(zmmio != NULL);
        /* fallback only keeps static analysis happy; the CHECKs above record
         * the failure if the lookup ever misses */
        if (zmsr == NULL) {
            zmsr = &sys.zones[0];
        }
        if (zmmio == NULL) {
            zmmio = &sys.zones[0];
        }
        CHECK(!zmmio->names_ok);
        /* Q3-03: an ambiguous control-shaped backend (duplicate long_term
         * name) is NOT telemetry-only: it stays in the required set, so the
         * apply must fail with zero writes instead of silently enforcing
         * only on the MSR backend */
        CHECK(zmmio->role == PC_ZONE_AMBIGUOUS);
        CHECK(pc_zone_required(zmmio));
        CHECK(!zmmio->is_control);
        CHECK(zmsr->is_control);
        pc_rapl_write_count_reset();
        int64_t applied = 0;
        bool partial = false;
        CHECK(!pc_rapl_apply_cap_ex(&p, &sys, 25.0, &applied, &partial));
        CHECK_EQ_I64(applied, 0);
        CHECK(!partial);
        CHECK_EQ_I64(pc_rapl_write_count(), 0);
        CHECK(zmmio->verify == PC_RAPL_VERIFY_AMBIGUOUS);
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
    }

    /* QA2-01: ceiling semantics — external lower limit is preserved, an
     * external raise above the ceiling is pulled back down */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q2-ceiling");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "40000000", "40000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        int64_t applied = 0;
        int preserved = 0;
        CHECK(pc_rapl_enforce_ceiling(&p, &sys, 65000000, &applied, &preserved));
        CHECK_EQ_I64(preserved, 1);
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "40000000") == 0);
        const pc_rapl_zone *zmsr = zone_by_entry(&sys, root, "intel-rapl:0");
        CHECK(zmsr != NULL);
        if (zmsr == NULL) {
            zmsr = &sys.zones[0];
        }
        CHECK(zmsr->verify == PC_RAPL_VERIFY_EXTERNAL_LIMIT);
        read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "65000000") == 0);
        const pc_rapl_zone *zmmio = zone_by_entry(&sys, root, "intel-rapl-mmio:0");
        CHECK(zmmio != NULL);
        if (zmmio == NULL) {
            zmmio = &sys.zones[0];
        }
        CHECK(zmmio->verify == PC_RAPL_VERIFY_APPLIED);
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "150000000") == 0);
    }

    /* QA2-03/08: unknown writable bounds -> conservative refusal; common
     * bounds are the intersection and are used consistently */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q2-unknown");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", NULL);
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        int64_t mn = 0;
        int64_t mx = 0;
        CHECK(!pc_rapl_system_bounds(&sys, &mn, &mx));
        int64_t applied = 0;
        CHECK(!pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
        int preserved = 0;
        CHECK(!pc_rapl_enforce_ceiling(&p, &sys, 25000000, &applied, &preserved));
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
    }
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q2-common");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "40000000", "150000000", "40000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        int64_t mn = 0;
        int64_t mx = 0;
        CHECK(pc_rapl_system_bounds(&sys, &mn, &mx));
        CHECK_EQ_I64(mx, 40000000);
    }

    /* QA2-06: per-zone stock values are used; clamping is detectable via readings */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q2-stock");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "40000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        pc_rapl_zone *zmsr = zone_by_entry(&sys, root, "intel-rapl:0");
        pc_rapl_zone *zmmio = zone_by_entry(&sys, root, "intel-rapl-mmio:0");
        CHECK(zmsr != NULL);
        CHECK(zmmio != NULL);
        if (zmsr == NULL) {
            zmsr = &sys.zones[0];
        }
        if (zmmio == NULL) {
            zmmio = &sys.zones[0];
        }
        zmsr->stock_pl1_uw = 100000000;
        zmsr->stock_pl2_uw = 115000000;
        zmmio->stock_pl1_uw = 200000000;
        zmmio->stock_pl2_uw = 95000000;
        CHECK(pc_rapl_restore_stock(&p, &sys, 100000000, 115000000));
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "100000000") == 0);
        read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "150000000") == 0);
        CHECK_EQ_I64(zmmio->pl1_uw, 150000000);
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "150000000") == 0);
    }

    /* QA2-09: both samples validated against the counter range */
    CHECK_NEAR(pc_energy_power_w(2000000, 5000000, 1000000, 1.0), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(0, 2000000, 1000000, 1.0), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(0, 500000, 1000000, INFINITY), -1.0, 1e-9);
    CHECK_NEAR(pc_energy_power_w(999000000, 1000000, 1000000000, 1.0), 2.0, 1e-9);
}

/* recursive remove helper for "zone disappeared" fixtures */
static int rm_cb(const char *fpath, const struct stat *sb, int typeflag, struct FTW *ftwbuf)
{
    (void)sb;
    (void)typeflag;
    (void)ftwbuf;
    return remove(fpath);
}

static void rm_rf(const char *path)
{
    nftw(path, rm_cb, 16, FTW_DEPTH | FTW_PHYS);
}

/* Q3 acceptance fixtures. All run against isolated virtual sysfs only. */
static void test_qa3_ceiling(const char *tmp)
{
    /* ---- Q3-01: ceiling semantics, per-attribute, no raises, no rewrites ---- */
        /* (a) PL1=65 W, PL2=20 W under a 65 W ceiling: PL2 is a valid lower
         * external limit -> preserved, ZERO writes, PL4 untouched */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-65-20");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "65000000", "20000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_rapl_write_count_reset();
            int64_t applied = 0;
            int preserved = 0;
            bool partial = false;
            CHECK(pc_rapl_enforce_ceiling_ex(&p, &sys, 65000000, &applied, &preserved, &partial));
            CHECK_EQ_I64(preserved, 1);
            CHECK(!partial);
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
            CHECK_EQ_I64(applied, 65000000);
            CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_EXTERNAL_LIMIT);
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "65000000") == 0);
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "20000000") == 0);
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "150000000") == 0);
        }
        /* (b) mirrored: PL1=20 W, PL2=65 W -> PL1 preserved independently */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-20-65");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "20000000", "65000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_rapl_write_count_reset();
            int64_t applied = 0;
            int preserved = 0;
            CHECK(pc_rapl_enforce_ceiling(&p, &sys, 65000000, &applied, &preserved));
            CHECK_EQ_I64(preserved, 1);
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
            CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_EXTERNAL_LIMIT);
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "20000000") == 0);
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "65000000") == 0);
        }
        /* (c) 64.5/65 under a 65 W ceiling: within the +-1 W tolerance -> already
         * compliant, no write, and the slightly lower PL1 is NOT raised */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-645-65");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "64500000", "65000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_rapl_write_count_reset();
            int64_t applied = 0;
            int preserved = 0;
            CHECK(pc_rapl_enforce_ceiling(&p, &sys, 65000000, &applied, &preserved));
            CHECK_EQ_I64(preserved, 0);
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
            CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_APPLIED);
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "64500000") == 0);
        }
        /* (d) ceiling below the supported minimum -> inability reported, never
         * clamped upward, zero writes */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-belowmin");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
            mkfile_in(zp, "constraint_0_min_power_uw", "15000000\n");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_rapl_write_count_reset();
            int64_t applied = 99;
            int preserved = 0;
            CHECK(!pc_rapl_enforce_ceiling(&p, &sys, 10000000, &applied, &preserved));
            CHECK_EQ_I64(applied, 0);
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "100000000") == 0);
        }
        /* (e) missing/unreadable reading -> refuse, no write */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-missing");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
            char f[PC_PATH_MAX];
            pc_join(f, sizeof(f), zp, "constraint_0_power_limit_uw");
            CHECK(unlink(f) == 0);
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_rapl_write_count_reset();
            int64_t applied = 0;
            int preserved = 0;
            CHECK(!pc_rapl_enforce_ceiling(&p, &sys, 65000000, &applied, &preserved));
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_1_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "115000000") == 0);
        }
        /* (f) two clean watchdog ticks on a compliant fixture -> zero writes */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-clean");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "25000000", "25000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_write_count_reset();
            for (int tick = 0; tick < 2; tick++) {
                pc_rapl_system sys;
                CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
                int64_t applied = 0;
                int preserved = 0;
                CHECK(pc_rapl_enforce_ceiling(&p, &sys, 25000000, &applied, &preserved));
                CHECK_EQ_I64(preserved, 0);
                CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_APPLIED);
            }
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
        }
        /* (g) persistent lower external limit: not drift, and enforcement keeps
         * it with zero writes; a RAISED limit above the ceiling is drift */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-extlower");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "40000000", "40000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            CHECK(!pc_rapl_check_drift(&p, &sys, 65000000));
            pc_rapl_write_count_reset();
            int64_t applied = 0;
            int preserved = 0;
            CHECK(pc_rapl_enforce_ceiling(&p, &sys, 65000000, &applied, &preserved));
            CHECK_EQ_I64(preserved, 1);
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
            /* now raise above the ceiling: drift, and enforcement lowers it */
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
            mkfile_in(zp, "constraint_0_power_limit_uw", "115000000\n");
            pc_rapl_system sys2;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys2), 1);
            CHECK(pc_rapl_check_drift(&p, &sys2, 65000000));
            CHECK(sys2.zones[0].verify == PC_RAPL_VERIFY_DRIFT_DETECTED);
            CHECK(pc_rapl_enforce_ceiling(&p, &sys2, 65000000, &applied, &preserved));
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "65000000") == 0);
        }}

static void test_qa3_status(const char *tmp)
{
    /* ---- Q3-02: truthful fresh status ---- */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-status");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
            int64_t applied = 0;
            CHECK(pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
            /* successful dual apply -> verified 2/2, enforcing, effective observed */
            pc_rapl_system fresh;
            CHECK_EQ_I64(pc_rapl_scan(&p, &fresh), 2);
            pc_status st;
            CHECK(pc_status_compute(&fresh, true, 25000000, 25000000, &st));
            pc_bounds sb;
            CHECK(pc_rapl_system_bounds_ex(&fresh, &sb));
            CHECK_EQ_I64(st.required, 2);
            CHECK_EQ_I64(st.verified, 2);
            CHECK(st.enforcing);
            CHECK(!st.partial);
            CHECK(st.worst == PC_RAPL_VERIFY_APPLIED);
            CHECK_EQ_I64(st.effective_uw, 25000000);
            CHECK_EQ_I64(st.ceiling_uw, 25000000);
            /* one zone mismatch -> partial, not enforcing, drift visible */
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
            mkfile_in(zp, "constraint_0_power_limit_uw", "90000000\n");
            CHECK_EQ_I64(pc_rapl_scan(&p, &fresh), 2);
            CHECK(pc_status_compute(&fresh, true, 25000000, 25000000, &st));
            CHECK_EQ_I64(st.verified, 1);
            CHECK(st.partial);
            CHECK(!st.enforcing);
            CHECK(st.worst == PC_RAPL_VERIFY_DRIFT_DETECTED);
            /* lower external limits -> compliant/external state, still enforcing */
            rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
            mkfile_in(zp, "constraint_0_power_limit_uw", "40000000\n");
            mkfile_in(zp, "constraint_1_power_limit_uw", "40000000\n");
            rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
            mkfile_in(zp, "constraint_0_power_limit_uw", "40000000\n");
            mkfile_in(zp, "constraint_1_power_limit_uw", "40000000\n");
            CHECK_EQ_I64(pc_rapl_scan(&p, &fresh), 2);
            CHECK(pc_status_compute(&fresh, true, 65000000, 65000000, &st));
            CHECK_EQ_I64(st.external, 2);
            CHECK_EQ_I64(st.verified, 2);
            CHECK(st.enforcing);
            CHECK(st.worst == PC_RAPL_VERIFY_EXTERNAL_LIMIT);
            CHECK_EQ_I64(st.effective_uw, 40000000);
            /* both zones gone -> unavailable, never stale data */
            char pcdir[PC_PATH_MAX];
            pc_join(pcdir, sizeof(pcdir), root, "class/powercap");
            rm_rf(pcdir);
            pc_rapl_system gone;
            CHECK_EQ_I64(pc_rapl_scan(&p, &gone), 0);
            memset(&gone, 0, sizeof(gone));
            gone.count = 1;
            gone.zones[0].present = true;
            gone.zones[0].verify = PC_RAPL_VERIFY_APPLIED; /* stale cache */
            CHECK(pc_status_compute(&gone, false, 65000000, 65000000, &st));
            CHECK(!st.scan_ok);
            CHECK(!st.have_zone);
            CHECK(!st.enforcing);
            CHECK(st.worst == PC_RAPL_VERIFY_UNAVAILABLE);
            /* no active cap -> not enforcing */
            CHECK_EQ_I64(pc_rapl_scan(&p, &fresh), 0);
        }
        {
            /* no active cap: not enforcing, but zones readable -> verified */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-nocap");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_status st;
            CHECK(pc_status_compute(&sys, true, 0, 0, &st));
            CHECK(!st.have_limit);
            CHECK(!st.enforcing);
            CHECK(!st.partial);
            CHECK_EQ_I64(st.required, 1);
            CHECK_EQ_I64(st.verified, 1);
        }}

static void test_qa3_partial(const char *tmp)
{
    /* ---- Q3-03: partial writes / write-after-preflight failure ---- */
        {
            /* /dev/full: access(W_OK) succeeds (0666) but the write fails ENOSPC
             * -> preflight passes, PL1 write ok, PL2 write fails: partial */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-devfull");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
            mklink_in(zp, "constraint_1_power_limit_uw", "/dev/full");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
            const pc_rapl_zone *zmsr = zone_by_entry(&sys, root, "intel-rapl:0");
            const pc_rapl_zone *zmmio = zone_by_entry(&sys, root, "intel-rapl-mmio:0");
            CHECK(zmsr != NULL && zmmio != NULL);
            int64_t applied = 0;
            bool partial = false;
            CHECK(!pc_rapl_apply_cap_ex(&p, &sys, 25.0, &applied, &partial));
            CHECK(partial);
            CHECK_EQ_I64(applied, 25000000);
            /* MSR zone fully applied; MMIO PL1 written, PL2 failed -> locked */
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "25000000") == 0);
            read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "25000000") == 0);
            CHECK(zmsr->verify == PC_RAPL_VERIFY_APPLIED);
            CHECK(zmmio->verify == PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE);
        }
        {
            /* /dev/null: write "succeeds" but read-back fails -> locked, partial */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-devnull");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
            mklink_in(zp, "constraint_0_power_limit_uw", "/dev/null");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            int64_t applied = 0;
            bool partial = false;
            CHECK(!pc_rapl_apply_cap_ex(&p, &sys, 25.0, &applied, &partial));
            CHECK(partial);
            CHECK_EQ_I64(applied, 0);
            CHECK(sys.zones[0].verify == PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE);
        }
        {
            /* zone disappears after scan -> preflight refuses, zero writes,
             * marked unavailable; check_drift flags it so watchdog re-applies */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-gone");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
            rm_rf(zp);
            pc_rapl_write_count_reset();
            int64_t applied = 0;
            bool partial = false;
            CHECK(!pc_rapl_apply_cap_ex(&p, &sys, 25.0, &applied, &partial));
            CHECK_EQ_I64(applied, 0);
            CHECK(!partial);
            CHECK_EQ_I64(pc_rapl_write_count(), 0);
            const pc_rapl_zone *zmmio = zone_by_entry(&sys, root, "intel-rapl-mmio:0");
            CHECK(zmmio != NULL);
            if (zmmio == NULL) {
                zmmio = &sys.zones[0];
            }
            CHECK(zmmio->verify == PC_RAPL_VERIFY_UNAVAILABLE);
            CHECK(pc_rapl_check_drift(&p, &sys, 25000000));
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "100000000") == 0);
        }
        {
            /* a genuine single supported backend still succeeds, with a
             * positively telemetry-only zone (energy, no constraint files)
             * present but excluded from the required set */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-single");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            /* telemetry-only package zone: energy but NO constraint files */
            char zp2[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl:1", zp2, sizeof(zp2));
            mkfile_in(zp2, "name", "package-1\n");
            mkfile_in(zp2, "energy_uj", "1000\n");
            mkfile_in(zp2, "max_energy_range_uj", "262143328850\n");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
            CHECK_EQ_I64(pc_rapl_system_required(&sys), 1);
            const pc_rapl_zone *ztele = zone_by_entry(&sys, root, "intel-rapl:1");
            CHECK(ztele != NULL);
            if (ztele == NULL) {
                ztele = &sys.zones[0];
            }
            CHECK(ztele->role == PC_ZONE_TELEMETRY_ONLY);
            CHECK(!pc_zone_required(ztele));
            int64_t applied = 0;
            CHECK(pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
            CHECK_EQ_I64(applied, 25000000);
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "25000000") == 0);
        }}

static void test_qa3_stock(const char *tmp)
{
    /* ---- Q3-04: bounds provenance + per-zone stock persistence ---- */
        {
            /* R11 provenance: a 40 W current reading is NOT a ceiling candidate;
             * with no firmware max and a persisted stock of 100 W, the ceiling is
             * 100 W with OBSERVED provenance */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-prov-obs");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "40000000", "40000000", "150000000", NULL);
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            sys.zones[0].stock_pl1_uw = 100000000;
            sys.zones[0].stock_pl2_uw = 115000000;
            pc_bounds b;
            CHECK(pc_rapl_bounds_ex(&sys.zones[0], &b));
            CHECK_EQ_I64(b.max_uw, 115000000);
            CHECK(b.max_src == PC_BOUNDS_OBSERVED);
        }
        {
            /* firmware-advertised max wins provenance label when it is the max */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-prov-fw");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "40000000", "40000000", "150000000", "40000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_bounds b;
            CHECK(pc_rapl_bounds_ex(&sys.zones[0], &b));
            CHECK_EQ_I64(b.max_uw, 40000000);
            CHECK(b.max_src == PC_BOUNDS_FIRMWARE);
            /* contradictory minimum (min 50 W > max 40 W): bounds unknown, no max/2 */
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
            mkfile_in(zp, "constraint_0_min_power_uw", "50000000\n");
            pc_rapl_system sys2;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys2), 1);
            CHECK(!pc_rapl_bounds_ex(&sys2.zones[0], &b));
        }
        {
            /* per-zone stock save/load roundtrip with distinct zone defaults */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-stock-zones");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "25000000", "25000000", "150000000", "115000000");
            mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                         "25000000", "25000000", "150000000", "40000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            mkdir_p(p.state_dir);
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
            pc_zone_stock obs[PC_RAPL_MAX_ZONES];
            int on = pc_stock_capture(&p, &sys, obs, PC_RAPL_MAX_ZONES);
            CHECK_EQ_I64(on, 2);
            /* persisted stock from "first boot" with distinct per-zone defaults */
            const pc_zone_stock persisted[2] = {
                { "intel-rapl:0", 100000000, 115000000 },
                { "intel-rapl-mmio:0", 40000000, 40000000 },
            };
            pc_stock_merge(obs, on, persisted, 2);
            CHECK(pc_state_save_zones(&p, 25000000, 150000000, obs, on));
            int64_t l = 0, q = 0;
            pc_zone_stock loaded[PC_RAPL_MAX_ZONES];
            int ln = 0;
            CHECK(pc_state_load_zones(&p, &l, &q, loaded, PC_RAPL_MAX_ZONES, &ln));
            CHECK_EQ_I64(l, 25000000);
            CHECK_EQ_I64(q, 150000000);
            CHECK_EQ_I64(ln, 2);
            const pc_zone_stock *a = pc_stock_find(loaded, ln, "intel-rapl:0");
            const pc_zone_stock *b = pc_stock_find(loaded, ln, "intel-rapl-mmio:0");
            CHECK(a != NULL && b != NULL);
            if (a == NULL) {
                a = &loaded[0];
            }
            if (b == NULL) {
                b = &loaded[0];
            }
            CHECK_EQ_I64(a->pl1_uw, 100000000);
            CHECK_EQ_I64(a->pl2_uw, 115000000);
            CHECK_EQ_I64(b->pl1_uw, 40000000);
            /* legacy 4-key reader still works on the new file (globals = max) */
            int64_t l2 = 0, q2 = 0, s1 = 0, s2 = 0;
            CHECK(pc_state_load(&p, &l2, &q2, &s1, &s2));
            CHECK_EQ_I64(s1, 100000000);
            CHECK_EQ_I64(s2, 115000000);
            /* restore uses per-zone stock: MSR zone -> 100/115 W, MMIO zone ->
             * clamped to its own 40 W firmware ceiling */
            pc_rapl_system rsys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &rsys), 2);
            for (int i = 0; i < rsys.count; i++) {
                const char *slash = strrchr(rsys.zones[i].dir, '/');
                const char *base = slash != NULL ? slash + 1 : rsys.zones[i].dir;
                const pc_zone_stock *ps = pc_stock_find(loaded, ln, base);
                if (ps != NULL) {
                    rsys.zones[i].stock_pl1_uw = ps->pl1_uw;
                    rsys.zones[i].stock_pl2_uw = ps->pl2_uw;
                }
            }
            /* globals are the fallback; per-zone persisted stock wins per zone */
            CHECK(pc_rapl_restore_stock(&p, &rsys, 100000000, 115000000));
            char buf[64];
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "100000000") == 0);
            read_file_str(root, "class/powercap/intel-rapl-mmio:0/constraint_0_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "40000000") == 0);
            /* PL4 untouched by restore */
            read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
            CHECK(strcmp(buf, "150000000") == 0);
        }
        {
            /* persistence failure: runtime state diverges from saved state;
             * after a failed save, a restart reads the last good file */
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-persist-fail");
            mkdir_p(root);
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            mkdir_p(p.state_dir);
            const pc_zone_stock z1[1] = { { "intel-rapl:0", 100000000, 115000000 } };
            CHECK(pc_state_save_zones(&p, 25000000, 150000000, z1, 1));
            CHECK(chmod(p.state_dir, 0555) == 0);
            const pc_zone_stock z2[1] = { { "intel-rapl:0", 200000000, 200000000 } };
            CHECK(!pc_state_save_zones(&p, 65000000, 150000000, z2, 1));
            CHECK(chmod(p.state_dir, 0755) == 0);
            int64_t l = 0, q = 0;
            pc_zone_stock loaded[PC_RAPL_MAX_ZONES];
            int ln = 0;
            CHECK(pc_state_load_zones(&p, &l, &q, loaded, PC_RAPL_MAX_ZONES, &ln));
            CHECK_EQ_I64(l, 25000000);
            const pc_zone_stock *a = pc_stock_find(loaded, ln, "intel-rapl:0");
            CHECK(a != NULL);
            if (a == NULL) {
                a = &loaded[0];
            }
            CHECK_EQ_I64(a->pl1_uw, 100000000);
            /* corrupt file (duplicate field) is rejected */
            char f[PC_PATH_MAX];
            pc_join(f, sizeof(f), p.state_dir, "limit.conf");
            mkfile(root, "state/limit.conf",
                   "limit_uw=25000000\norig_pl4_uw=150000000\nzone.intel-rapl:0.pl1_uw=1\nzone.intel-rapl:0.pl1_uw=2\n");
            CHECK(!pc_state_load_zones(&p, &l, &q, loaded, PC_RAPL_MAX_ZONES, &ln));
        }}

static void test_qa3_power(const char *tmp)
{
    /* ---- Q3-05: power sample validity ---- */
        {
            char root[PC_PATH_MAX];
            tpath(root, sizeof(root), tmp, "q3-power");
            mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                         "100000000", "115000000", "150000000", "115000000");
            pc_paths p;
            memset(&p, 0, sizeof(p));
            pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
            pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
            pc_rapl_system sys;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_power_sample s;
            pc_power_sample_init(&s);
            pc_power_sample_update(&s, &sys, 1.0);
            CHECK(!s.valid); /* first sample only primes */
            char zp[PC_PATH_MAX];
            rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
            mkfile_in(zp, "energy_uj", "2001000\n"); /* 1000 -> 2001000 over 2 s = 1.0 W */
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_power_sample_update(&s, &sys, 3.0);
            CHECK(s.valid);
            CHECK_NEAR(s.power_w, 1.0, 1e-9);
            /* counter range change -> sample reset, nothing stale shown */
            mkfile_in(zp, "max_energy_range_uj", "100000000\n");
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
            pc_power_sample_update(&s, &sys, 4.0);
            CHECK(!s.valid);
            CHECK(!s.primed || s.range_uj == 100000000);
            /* non-finite timestamp -> invalid */
            pc_power_sample_update(&s, &sys, NAN);
            CHECK(!s.valid);
            /* device disappears -> reset */
            rm_rf(zp);
            pc_rapl_system sys2;
            CHECK_EQ_I64(pc_rapl_scan(&p, &sys2), 0);
            pc_power_sample_update(&s, &sys2, 5.0);
            CHECK(!s.valid);
            CHECK(!s.primed);
            pc_power_sample_reset(&s);
            CHECK(!s.valid && !s.primed);
        }
    }

/* R4-01: a failed/malformed refresh read must invalidate the reading; the
 * automatic path refuses with zero writes instead of using the stale value */
static void test_qa4_validity(const char *tmp)
{
    for (int i = 0; i < 3; i++) {
        char root[PC_PATH_MAX];
        char sub[64];
        snprintf(sub, sizeof(sub), "q4-stale%d", i);
        tpath(root, sizeof(root), tmp, sub);
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "65000000", "65000000", "150000000", "115000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        CHECK(sys.zones[0].pl1_valid && sys.zones[0].pl2_valid);
        /* corrupt the chosen attribute(s) AFTER the scan: the refresh read
         * fails, the stale cached value must NOT be used */
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
        if (i == 0 || i == 2) {
            mkfile_in(zp, "constraint_0_power_limit_uw", "?\n");
        }
        if (i == 1 || i == 2) {
            mkfile_in(zp, "constraint_1_power_limit_uw", "?\n");
        }
        pc_rapl_write_count_reset();
        int64_t applied = 0;
        int preserved = 0;
        bool partial = false;
        CHECK(!pc_rapl_enforce_ceiling_ex(&p, &sys, 25000000, &applied, &preserved, &partial));
        CHECK_EQ_I64(pc_rapl_write_count(), 0);
        CHECK(!partial);
        /* status must show the zone unavailable, not the stale 65 W */
        pc_rapl_system fresh;
        CHECK_EQ_I64(pc_rapl_scan(&p, &fresh), 1);
        pc_status st;
        CHECK(pc_status_compute(&fresh, true, 25000000, 25000000, &st));
        CHECK_EQ_I64(st.verified, 0);
        CHECK(!st.enforcing);
        CHECK(st.worst == PC_RAPL_VERIFY_UNAVAILABLE);
    }
    /* permission-level read failure (chmod 0000) invalidates too */
    {
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q4-staleperm");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "65000000", "65000000", "150000000", "115000000");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
        char f[PC_PATH_MAX];
        pc_join(f, sizeof(f), zp, "constraint_0_power_limit_uw");
        CHECK(chmod(f, 0000) == 0);
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
        CHECK(!sys.zones[0].pl1_valid);
        pc_rapl_write_count_reset();
        int64_t applied = 0;
        int preserved = 0;
        CHECK(!pc_rapl_enforce_ceiling(&p, &sys, 25000000, &applied, &preserved));
        CHECK_EQ_I64(pc_rapl_write_count(), 0);
        CHECK(chmod(f, 0644) == 0);
    }
}

/* R4-02: known required identities missing from a scan stay required */
static void test_qa4_inventory(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "q4-inv");
    mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                 "25000000", "25000000", "150000000", "115000000");
    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    int64_t applied = 0;
    CHECK(pc_rapl_apply_cap(&p, &sys, 25.0, &applied));
    const char *missing[1] = { "intel-rapl-mmio:0" };
    pc_status st;
    CHECK(pc_status_compute_inv(&sys, true, 25000000, 25000000, missing, 1, &st));
    CHECK_EQ_I64(st.required, 2);
    CHECK_EQ_I64(st.verified, 1);
    CHECK(st.partial);
    CHECK(!st.enforcing);
    CHECK(st.worst == PC_RAPL_VERIFY_UNAVAILABLE);
    CHECK(strstr(st.zonestat, "intel-rapl-mmio:0:unavailable") != NULL);
    /* scan failure with known inventory: still counted, still unavailable */
    CHECK(pc_status_compute_inv(NULL, false, 25000000, 25000000, missing, 1, &st));
    CHECK(!st.scan_ok);
    CHECK_EQ_I64(st.required, 1);
    CHECK(!st.enforcing);
    CHECK(st.worst == PC_RAPL_VERIFY_UNAVAILABLE);
    /* no missing members: unchanged behavior */
    CHECK(pc_status_compute_inv(&sys, true, 25000000, 25000000, NULL, 0, &st));
    CHECK_EQ_I64(st.required, 1);
    CHECK(st.enforcing);
    CHECK(st.worst == PC_RAPL_VERIFY_APPLIED);
}

/* R4-03: union merge keeps offline snapshots; loaders are transactional */
static void test_qa4_stock(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "q4-stocku");
    mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                 "25000000", "25000000", "150000000", "115000000");
    mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                 "25000000", "25000000", "150000000", "40000000");
    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
    mkdir_p(p.state_dir);
    /* first boot captured distinct per-zone stock */
    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
    const pc_rapl_zone *zm = zone_by_entry(&sys, root, "intel-rapl:0");
    const pc_rapl_zone *zd = zone_by_entry(&sys, root, "intel-rapl-mmio:0");
    CHECK(zm != NULL && zd != NULL);
    pc_zone_stock obs[PC_RAPL_MAX_ZONES];
    int on = pc_stock_capture(&p, &sys, obs, PC_RAPL_MAX_ZONES);
    CHECK_EQ_I64(on, 2);
    for (int i = 0; i < on; i++) {
        if (strcmp(obs[i].id, "intel-rapl:0") == 0) {
            obs[i].pl1_uw = 100000000;
            obs[i].pl2_uw = 115000000;
        } else {
            obs[i].pl1_uw = 40000000;
            obs[i].pl2_uw = 50000000;
        }
    }
    CHECK(pc_state_save_zones(&p, 25000000, 150000000, obs, on));
    /* restart with MMIO missing: load keeps its snapshot, union merge keeps
     * it in the live stock list, and the file rewrite retains it (K3) */
    char zp[PC_PATH_MAX];
    rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
    rm_rf(zp);
    int64_t l = 1, q = 1;
    pc_zone_stock loaded[PC_RAPL_MAX_ZONES];
    int ln = 99;
    CHECK(pc_state_load_zones(&p, &l, &q, loaded, PC_RAPL_MAX_ZONES, &ln));
    CHECK_EQ_I64(ln, 2);
    const pc_zone_stock *ld = pc_stock_find(loaded, ln, "intel-rapl-mmio:0");
    CHECK(ld != NULL);
    if (ld == NULL) {
        ld = &loaded[0];
    }
    CHECK_EQ_I64(ld->pl1_uw, 40000000);
    CHECK_EQ_I64(ld->pl2_uw, 50000000);
    pc_rapl_system sys2;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys2), 1);
    pc_zone_stock obs2[PC_RAPL_MAX_ZONES];
    int on2 = pc_stock_capture(&p, &sys2, obs2, PC_RAPL_MAX_ZONES);
    CHECK_EQ_I64(on2, 1);
    pc_stock_merge(obs2, on2, loaded, ln);
    on2 = pc_stock_merge_offline(obs2, on2, PC_RAPL_MAX_ZONES, loaded, ln);
    CHECK_EQ_I64(on2, 2);
    CHECK(pc_state_save_zones(&p, 25000000, 150000000, obs2, on2));
    char buf[4096];
    char f[PC_PATH_MAX];
    pc_join(f, sizeof(f), p.state_dir, "limit.conf");
    CHECK(pc_read_text(f, buf, sizeof(buf)));
    CHECK(strstr(buf, "zone.intel-rapl-mmio:0.pl1_uw=40000000") != NULL);
    /* K12: corrupt duplicate target -> transactional refusal, outputs zeroed */
    mkfile(root, "state/limit.conf", "limit_uw=45000000\nlimit_uw=65000000\n");
    l = 99;
    q = 99;
    ln = 99;
    CHECK(!pc_state_load_zones(&p, &l, &q, loaded, PC_RAPL_MAX_ZONES, &ln));
    CHECK_EQ_I64(l, 0);
    CHECK_EQ_I64(ln, 0);
    int64_t l2 = 99, q2 = 99, s1 = 99, s2 = 99;
    CHECK(!pc_state_load(&p, &l2, &q2, &s1, &s2));
    CHECK_EQ_I64(l2, 0);
    CHECK_EQ_I64(s1, 0);
    /* duplicate zone field -> corrupt */
    mkfile(root, "state/limit.conf",
           "limit_uw=25000000\nzone.intel-rapl:0.pl1_uw=1\nzone.intel-rapl:0.pl1_uw=2\n");
    CHECK(!pc_state_load_zones(&p, &l, &q, loaded, PC_RAPL_MAX_ZONES, &ln));
    CHECK_EQ_I64(l, 0);
}

/* R4-04: restore preflight refuses ambiguous/unmatched zones with zero
 * writes; post-preflight write failure reports partial */
static void test_qa4_restore(const char *tmp)
{
    {
        /* ambiguous required zone blocks restore entirely (K10/K11) */
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q4-restore-ambig");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "115000000");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
        mkfile_in(zp, "constraint_1_name", "other\n");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        for (int i = 0; i < sys.count; i++) {
            sys.zones[i].stock_pl1_uw = 100000000;
            sys.zones[i].stock_pl2_uw = 115000000;
        }
        pc_rapl_write_count_reset();
        bool partial = false;
        CHECK(!pc_rapl_restore_stock_ex(&p, &sys, 100000000, 115000000, &partial));
        CHECK(!partial);
        CHECK_EQ_I64(pc_rapl_write_count(), 0);
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "25000000") == 0);
    }
    {
        /* unmatched zone with per-zone mode (global args 0) refuses (K5) */
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q4-restore-unmatched");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "100000000", "115000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl:1", "long_term\n", "short_term\n", "peak_power\n",
                     "30000000", "35000000", "150000000", "115000000");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        /* only intel-rapl:0 has a matched snapshot */
        pc_rapl_zone *z0 = zone_by_entry(&sys, root, "intel-rapl:0");
        pc_rapl_zone *z1 = zone_by_entry(&sys, root, "intel-rapl:1");
        CHECK(z0 != NULL && z1 != NULL);
        if (z0 == NULL) {
            z0 = &sys.zones[0];
        }
        if (z1 == NULL) {
            z1 = &sys.zones[1];
        }
        z0->stock_pl1_uw = 100000000;
        z0->stock_pl2_uw = 115000000;
        (void)z1;
        /* z1 unmatched: stock 0, globals 0 -> refuse, zero writes */
        pc_rapl_write_count_reset();
        bool partial = false;
        CHECK(!pc_rapl_restore_stock_ex(&p, &sys, 0, 0, &partial));
        CHECK_EQ_I64(pc_rapl_write_count(), 0);
        char buf[64];
        read_file_str(root, "class/powercap/intel-rapl:1/constraint_0_power_limit_uw", buf, sizeof(buf));
        CHECK(strcmp(buf, "30000000") == 0);
    }
    {
        /* post-preflight write failure -> partial (K9) */
        char root[PC_PATH_MAX];
        tpath(root, sizeof(root), tmp, "q4-restore-partial");
        mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "115000000");
        mk_zone_named(root, "intel-rapl-mmio:0", "long_term\n", "short_term\n", "peak_power\n",
                     "25000000", "25000000", "150000000", "115000000");
        char zp[PC_PATH_MAX];
        rapl_zone_dir(root, "intel-rapl-mmio:0", zp, sizeof(zp));
        mklink_in(zp, "constraint_0_power_limit_uw", "/dev/full");
        pc_paths p;
        memset(&p, 0, sizeof(p));
        pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
        pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
        pc_rapl_system sys;
        CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 2);
        for (int i = 0; i < sys.count; i++) {
            sys.zones[i].stock_pl1_uw = 100000000;
            sys.zones[i].stock_pl2_uw = 115000000;
        }
        bool partial = false;
        CHECK(!pc_rapl_restore_stock_ex(&p, &sys, 0, 0, &partial));
        CHECK(partial);
    }
}

/* R4-05: power sample keyed by source identity AND slot AND range */
static void test_qa4_power(const char *tmp)
{
    (void)tmp;
    pc_power_sample s;
    pc_power_sample_init(&s);
    pc_rapl_system sys;
    memset(&sys, 0, sizeof(sys));
    sys.count = 2;
    sys.energy_idx = 0;
    pc_copy(sys.zones[0].dir, sizeof(sys.zones[0].dir), "fx/class/powercap/intel-rapl:0");
    sys.zones[0].has_energy = true;
    sys.zones[0].energy_uj = 1000000;
    sys.zones[0].max_energy_range_uj = 100000000;
    pc_copy(sys.zones[1].dir, sizeof(sys.zones[1].dir), "fx/class/powercap/intel-rapl-mmio:0");
    sys.zones[1].has_energy = true;
    sys.zones[1].energy_uj = 1000000;
    sys.zones[1].max_energy_range_uj = 100000000;
    pc_power_sample_update(&s, &sys, 1.0);
    CHECK(!s.valid);
    sys.zones[0].energy_uj = 26000000; /* +25 MJ over 1 s -> 25 W */
    pc_power_sample_update(&s, &sys, 2.0);
    CHECK(s.valid);
    CHECK_NEAR(s.power_w, 25.0, 1e-9);
    /* T1/T2: different source identity at the SAME slot+range invalidates */
    sys.energy_idx = 0;
    sys.zones[0] = sys.zones[1];
    sys.zones[0].energy_uj = 26000000;
    pc_power_sample_update(&s, &sys, 3.0);
    CHECK(!s.valid);
    /* T3: same source identity at a DIFFERENT slot re-primes conservatively */
    pc_power_sample_update(&s, &sys, 4.0);
    sys.energy_idx = 1;
    sys.zones[1] = sys.zones[0];
    sys.zones[1].energy_uj = 51000000;
    pc_power_sample_update(&s, &sys, 5.0);
    CHECK(!s.valid);
    /* same slot, same identity, same range continues correctly */
    sys.energy_idx = 0;
    pc_power_sample_update(&s, &sys, 6.0);
    CHECK(!s.valid); /* re-primed by the slot move */
    sys.zones[0].energy_uj = 51000000;
    pc_power_sample_update(&s, &sys, 7.0);
    CHECK(s.valid);
    CHECK_NEAR(s.power_w, 25.0, 1e-9);
}

/* ---- FINAL round F1: strict transactional state parsing (S01-S19) --------
 * Both loaders share one validator; valid records load, invalid records are
 * rejected with ALL outputs cleared and the file is never rewritten. */
typedef struct {
    bool legacy;
    bool zones;
    int64_t l;
    int64_t q;
    int64_t s1;
    int64_t s2;
    int64_t zl;
    int64_t zq;
    int zn;
    pc_zone_stock zst[PC_RAPL_MAX_ZONES];
} final_load_out;

static void final_run_load(const pc_paths *p, const char *root, const char *record, final_load_out *o)
{
    mkfile(root, "state/limit.conf", record);
    char f[PC_PATH_MAX];
    pc_join(f, sizeof(f), p->state_dir, "limit.conf");
    char before[8192];
    char after[8192];
    CHECK(pc_read_text(f, before, sizeof(before)));
    o->l = -1;
    o->q = -1;
    o->s1 = -1;
    o->s2 = -1;
    o->zl = -1;
    o->zq = -1;
    o->zn = -1;
    memset(o->zst, 0xa5, sizeof(o->zst));
    o->legacy = pc_state_load(p, &o->l, &o->q, &o->s1, &o->s2);
    o->zones = pc_state_load_zones(p, &o->zl, &o->zq, o->zst, PC_RAPL_MAX_ZONES, &o->zn);
    CHECK(pc_read_text(f, after, sizeof(after)));
    CHECK(strcmp(before, after) == 0); /* loaders never rewrite the file */
}

static void final_expect_invalid(const pc_paths *p, const char *root, const char *record)
{
    final_load_out o;
    final_run_load(p, root, record, &o);
    CHECK(!o.legacy);
    CHECK(!o.zones);
    CHECK_EQ_I64(o.l, 0);
    CHECK_EQ_I64(o.q, 0);
    CHECK_EQ_I64(o.s1, 0);
    CHECK_EQ_I64(o.s2, 0);
    CHECK_EQ_I64(o.zl, 0);
    CHECK_EQ_I64(o.zq, 0);
    CHECK_EQ_I64(o.zn, 0);
    pc_zone_stock zero[PC_RAPL_MAX_ZONES];
    memset(zero, 0, sizeof(zero));
    CHECK(memcmp(o.zst, zero, sizeof(zero)) == 0); /* ALL outputs cleared */
}

static void test_qa_final_state_valid(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "qfinal-state-valid");
    mkdir_p(root);
    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
    mkdir_p(p.state_dir);
    const char *L = "limit_uw=25000000\n";
    const char *G = "orig_pl4_uw=150000000\norig_pl1_uw=100000000\norig_pl2_uw=115000000\n";
    const char *A = "zone.intel-rapl:0.pl1_uw=100000000\n";
    const char *B = "zone.intel-rapl:0.pl2_uw=115000000\n";
    char rec[4096];
    /* S01: valid modern snapshot */
    snprintf(rec, sizeof(rec), "%s%s%s%s", L, G, A, B);
    final_load_out o;
    final_run_load(&p, root, rec, &o);
    CHECK(o.legacy);
    CHECK(o.zones);
    CHECK_EQ_I64(o.l, 25000000);
    CHECK_EQ_I64(o.q, 150000000);
    CHECK_EQ_I64(o.s1, 100000000);
    CHECK_EQ_I64(o.s2, 115000000);
    CHECK_EQ_I64(o.zl, 25000000);
    CHECK_EQ_I64(o.zq, 150000000);
    CHECK_EQ_I64(o.zn, 1);
    const pc_zone_stock *zs = pc_stock_find(o.zst, o.zn, "intel-rapl:0");
    CHECK(zs != NULL);
    if (zs == NULL) {
        zs = &o.zst[0];
    }
    CHECK_EQ_I64(zs->pl1_uw, 100000000);
    CHECK_EQ_I64(zs->pl2_uw, 115000000);
    /* S02: valid legacy snapshot (no zone lines) still loads in both */
    snprintf(rec, sizeof(rec), "%s%s", L, G);
    final_run_load(&p, root, rec, &o);
    CHECK(o.legacy);
    CHECK(o.zones);
    CHECK_EQ_I64(o.zl, 25000000);
    CHECK_EQ_I64(o.zn, 0);
    /* valid INACTIVE record: limit_uw=0 present and well-formed — the record
     * is valid (zone loader true, target 0) while the legacy call reports
     * "no active cap" (false) with outputs still set (public contract) */
    snprintf(rec, sizeof(rec), "limit_uw=0\n%s", G);
    final_run_load(&p, root, rec, &o);
    CHECK(!o.legacy);
    CHECK(o.zones);
    CHECK_EQ_I64(o.zl, 0);
    CHECK_EQ_I64(o.q, 150000000);
    CHECK_EQ_I64(o.s1, 100000000);
    /* early I/O failure (absent file) also clears every output */
    {
        pc_paths p2;
        memset(&p2, 0, sizeof(p2));
        pc_copy(p2.sysfs_root, sizeof(p2.sysfs_root), root);
        pc_join(p2.state_dir, sizeof(p2.state_dir), root, "nonexistent");
        int64_t a = -1, b = -1, c = -1, d = -1;
        int zn = -1;
        pc_zone_stock zst[PC_RAPL_MAX_ZONES];
        memset(zst, 0xa5, sizeof(zst));
        CHECK(!pc_state_load(&p2, &a, &b, &c, &d));
        CHECK(!pc_state_load_zones(&p2, &a, &b, zst, PC_RAPL_MAX_ZONES, &zn));
        CHECK_EQ_I64(a, 0);
        CHECK_EQ_I64(b, 0);
        CHECK_EQ_I64(c, 0);
        CHECK_EQ_I64(d, 0);
        CHECK_EQ_I64(zn, 0);
        pc_zone_stock zero[PC_RAPL_MAX_ZONES];
        memset(zero, 0, sizeof(zero));
        CHECK(memcmp(zst, zero, sizeof(zero)) == 0);
    }
}

static void test_qa_final_state_invalid(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "qfinal-state-invalid");
    mkdir_p(root);
    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
    mkdir_p(p.state_dir);
    const char *L = "limit_uw=25000000\n";
    const char *G = "orig_pl4_uw=150000000\norig_pl1_uw=100000000\norig_pl2_uw=115000000\n";
    const char *A = "zone.intel-rapl:0.pl1_uw=100000000\n";
    const char *B = "zone.intel-rapl:0.pl2_uw=115000000\n";
    char rec[16384];
    /* S03-S19 invalid records (verify.py numbering) */
    snprintf(rec, sizeof(rec), "%s%s%s%s%s", L, G, A, B, L);
    final_expect_invalid(&p, root, rec); /* S03 duplicate numeric target */
    snprintf(rec, sizeof(rec), "%s%s%s%s%s", L, G, A, B, B);
    final_expect_invalid(&p, root, rec); /* S04 duplicate valid zone field */
    snprintf(rec, sizeof(rec), "%s%szone.intel-rapl:0.pl1_uw=0\n%s%s", L, G, A, B);
    final_expect_invalid(&p, root, rec); /* S05 duplicate zero-then-positive */
    snprintf(rec, sizeof(rec), "%s%s%s%s%s", L, G, A, B, "limit_uw=oops\n");
    final_expect_invalid(&p, root, rec); /* S06 duplicate invalid target */
    snprintf(rec, sizeof(rec), "%s%s%szone.intel-rapl:0.pl2_uw=oops\n", L, G, A);
    final_expect_invalid(&p, root, rec); /* S07 malformed zone PL2 */
    snprintf(rec, sizeof(rec), "%s%s%s", L, G, A);
    final_expect_invalid(&p, root, rec); /* S08 missing zone PL2 (unpaired) */
    snprintf(rec, sizeof(rec), "%s%s%s", L, G, B);
    final_expect_invalid(&p, root, rec); /* S09 missing zone PL1 (unpaired) */
    snprintf(rec, sizeof(rec), "%s%szone..pl1_uw=100000000\nzone..pl2_uw=115000000\n", L, G);
    final_expect_invalid(&p, root, rec); /* S10 empty zone id */
    snprintf(rec, sizeof(rec), "%s%szone.intel-rapl:0.pl1_uw.extra=100000000\n%s", L, G, B);
    final_expect_invalid(&p, root, rec); /* S11 unrecognized suffix */
    snprintf(rec, sizeof(rec), "%s%s%s%s%s", L, G, A, B, "orig_pl1_uw=45000000\n");
    final_expect_invalid(&p, root, rec); /* S12 duplicate global PL1 */
    snprintf(rec, sizeof(rec), "%s%s%szone.intel-rapl:0.pl2_uw=999999999\n", L, G, A);
    final_expect_invalid(&p, root, rec); /* S13 out-of-range zone value */
    snprintf(rec, sizeof(rec), "limit_uw=oops\n%s%s%s", G, A, B);
    final_expect_invalid(&p, root, rec); /* S14 malformed target */
    snprintf(rec, sizeof(rec), "%s%s%s", G, A, B);
    final_expect_invalid(&p, root, rec); /* S15 missing target field */
    snprintf(rec, sizeof(rec), "%s%s%szone.intel-rapl:0.pl2_uw=\n", L, G, A);
    final_expect_invalid(&p, root, rec); /* S16 empty zone value */
    snprintf(rec, sizeof(rec), "%sorig_pl4_uw=150000000\norig_pl1_uw=oops\norig_pl2_uw=115000000\n", L);
    final_expect_invalid(&p, root, rec); /* S17 malformed legacy PL1 */
    snprintf(rec, sizeof(rec), "%s%s%s%s%s", L, G, A, B, "orig_pl4_uw=150000000\n");
    final_expect_invalid(&p, root, rec); /* S18 duplicate peak */
    snprintf(rec, sizeof(rec), "%s%szone.intel-rapl:0.pl1_uw=oops\n%s", L, G, B);
    final_expect_invalid(&p, root, rec); /* S19 malformed zone PL1 */
    /* additional strictness: malformed line, empty file, >8 zones, oversize */
    snprintf(rec, sizeof(rec), "broken\n%s", L);
    final_expect_invalid(&p, root, rec); /* line without '=' */
    final_expect_invalid(&p, root, ""); /* empty file: no target */
    {
        int off = snprintf(rec, sizeof(rec), "%s%s", L, G);
        for (int i = 0; i < 9; i++) {
            char ln[64];
            int ll = snprintf(ln, sizeof(ln), "zone.z%d.pl1_uw=1\nzone.z%d.pl2_uw=2\n", i, i);
            if (ll < 0 || (size_t)ll >= sizeof(ln) || off < 0 ||
                (size_t)off + (size_t)ll >= sizeof(rec)) {
                break;
            }
            memcpy(rec + off, ln, (size_t)ll);
            off += ll;
        }
        if (off >= 0 && (size_t)off < sizeof(rec)) {
            rec[off] = '\0'; /* manual append: restore the NUL terminator */
        }
        final_expect_invalid(&p, root, rec); /* more zones than PC_RAPL_MAX_ZONES */
        memset(rec, 'x', 9000);
        rec[9000] = '\0'; /* >= read buffer: truncation must be rejected */
        final_expect_invalid(&p, root, rec);
    }
}

/* ---- FINAL round F2: committed ceiling vs temporary effective ceiling -----
 * Core-level separation: a temporary firmware max clamps the EFFECTIVE
 * applied ceiling, but the COMMITTED target is what persistence keeps. */
static void test_qa_final_ceiling(const char *tmp)
{
    char root[PC_PATH_MAX];
    tpath(root, sizeof(root), tmp, "qfinal-ceiling");
    mk_zone_named(root, "intel-rapl:0", "long_term\n", "short_term\n", "peak_power\n",
                 "100000000", "115000000", "150000000", "40000000"); /* fw max 40 W */
    pc_paths p;
    memset(&p, 0, sizeof(p));
    pc_copy(p.sysfs_root, sizeof(p.sysfs_root), root);
    pc_join(p.state_dir, sizeof(p.state_dir), root, "state");
    mkdir_p(p.state_dir);
    pc_rapl_system sys;
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    int64_t applied = 0;
    int preserved = 0;
    bool partial = false;
    pc_rapl_write_count_reset();
    /* committed ceiling 65 W, temporary bound 40 W -> effective applied 40 W */
    CHECK(pc_rapl_enforce_ceiling_ex(&p, &sys, 65000000, &applied, &preserved, &partial));
    CHECK_EQ_I64(applied, 40000000);
    CHECK(applied != 65000000); /* effective clamped, committed distinct */
    CHECK_EQ_I64(pc_rapl_write_count(), 2);
    /* persisting the COMMITTED target keeps 65 W durable across a reload */
    const pc_zone_stock st[1] = { { "intel-rapl:0", 100000000, 115000000 } };
    CHECK(pc_state_save_zones(&p, 65000000, 150000000, st, 1));
    int64_t l = 0;
    int64_t q = 0;
    pc_zone_stock ld[PC_RAPL_MAX_ZONES];
    int ln = 0;
    CHECK(pc_state_load_zones(&p, &l, &q, ld, PC_RAPL_MAX_ZONES, &ln));
    CHECK_EQ_I64(l, 65000000);
    CHECK_EQ_I64(q, 150000000);
    CHECK_EQ_I64(ln, 1);
    /* when the bound returns, the automatic path never raises power upward:
     * current 40 W is below the 65 W ceiling -> preserved, zero writes */
    char zp[PC_PATH_MAX];
    rapl_zone_dir(root, "intel-rapl:0", zp, sizeof(zp));
    mkfile_in(zp, "constraint_0_max_power_uw", "115000000\n");
    CHECK_EQ_I64(pc_rapl_scan(&p, &sys), 1);
    pc_rapl_write_count_reset();
    CHECK(pc_rapl_enforce_ceiling_ex(&p, &sys, 65000000, &applied, &preserved, &partial));
    CHECK_EQ_I64(pc_rapl_write_count(), 0);
    char buf[64];
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_0_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "40000000") == 0); /* still 40 W: never forced upward */
    read_file_str(root, "class/powercap/intel-rapl:0/constraint_2_power_limit_uw", buf, sizeof(buf));
    CHECK(strcmp(buf, "150000000") == 0); /* PL4 untouched */
}

int main(void)
{
    char tmp[] = "/tmp/pc_test_matrix_XXXXXX";
    CHECK(mkdtemp(tmp) != NULL);

    test_intel_pl4_preservation(tmp, "150000000");
    test_intel_pl4_preservation(tmp, "180000000");
    test_d3cold_guard(tmp);
    test_cpu_tuning(tmp);
    test_thermal(tmp);
    test_amd_readonly(tmp);
    test_adversarial(tmp);
    test_env_override(tmp);
    test_dual_rapl(tmp);
    test_swapped_indices(tmp);
    test_broken_bounds(tmp);
    test_firmware_lock(tmp);
    test_hetero_cores(tmp);
    test_amd_telemetry(tmp);
    test_hseries_stock_bounds(tmp);
    test_restart_persistence(tmp);
    test_qa_regressions(tmp);
    test_qa2_regressions(tmp);
    test_qa3_ceiling(tmp);
    test_qa3_status(tmp);
    test_qa3_partial(tmp);
    test_qa3_stock(tmp);
    test_qa3_power(tmp);
    test_qa4_validity(tmp);
    test_qa4_inventory(tmp);
    test_qa4_stock(tmp);
    test_qa4_restore(tmp);
    test_qa4_power(tmp);
    test_qa_final_state_valid(tmp);
    test_qa_final_state_invalid(tmp);
    test_qa_final_ceiling(tmp);

    return pc_report("hw-matrix");
}
