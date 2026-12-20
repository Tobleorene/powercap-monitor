#ifndef PC_CORE_H
#define PC_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define PC_DEFAULT_SYSFS_ROOT "/sys"
#define PC_DEFAULT_STATE_DIR "/var/lib/powercapd"
#define PC_ENV_SYSFS_ROOT "POWERCAP_SYSFS_ROOT"
#define PC_ENV_STATE_DIR "POWERCAP_STATE_DIR"

#define PC_PATH_MAX 4096
#define PC_NAME_MAX 256

#define PC_GPU_VENDOR_NVIDIA 0x10deu
#define PC_GPU_VENDOR_AMD 0x1002u
#define PC_GPU_SPIKE_MAX_W 300.0

#define PC_MIN_FREQ_FLOOR_KHZ 1200000

#define PC_RAPL_MAX_ZONES 8
#define PC_MAX_SANE_POWER_UW 300000000LL
#define PC_FALLBACK_MIN_W 15.0
#define PC_FALLBACK_MAX_W 150.0
#define PC_READBACK_TOLERANCE_UW 1000000LL

typedef struct {
    char sysfs_root[PC_PATH_MAX];
    char state_dir[PC_PATH_MAX];
} pc_paths;

void pc_paths_init(pc_paths *p);

bool pc_parse_i64(const char *s, int64_t *out);
bool pc_parse_u64(const char *s, uint64_t *out);
bool pc_parse_double(const char *s, double *out);
int64_t pc_clamp_i64(int64_t v, int64_t lo, int64_t hi);
double pc_clamp_double(double v, double lo, double hi);

bool pc_read_text(const char *path, char *buf, size_t bufsz);
bool pc_read_i64(const char *path, int64_t *out);
bool pc_read_u64(const char *path, uint64_t *out);
bool pc_write_text(const char *path, const char *text);
bool pc_atomic_write(const char *path, const char *text, unsigned int mode);
int pc_join(char *dst, size_t dstsz, const char *a, const char *b);
void pc_copy(char *dst, size_t dstsz, const char *src);
bool pc_path_exists(const char *path);
bool pc_path_is_dir(const char *path);

typedef enum {
    PC_RAPL_VERIFY_NONE = 0,
    PC_RAPL_VERIFY_APPLIED,
    PC_RAPL_VERIFY_EXTERNAL_LIMIT,
    PC_RAPL_VERIFY_LOCKED_BY_FIRMWARE,
    PC_RAPL_VERIFY_READ_ONLY,
    PC_RAPL_VERIFY_DRIFT_DETECTED
} pc_rapl_verify;

typedef struct {
    char dir[PC_PATH_MAX];
    char name[PC_NAME_MAX];
    char backend[16];
    int idx_long;
    int idx_short;
    int idx_peak;
    bool present;
    bool writable;
    bool has_energy;
    bool is_control;
    bool names_ok;
    bool w_long;
    bool w_short;
    pc_rapl_verify verify;
    int64_t min_power_uw;
    int64_t max_power_uw;
    int64_t c0_max_power_uw;
    int64_t c1_max_power_uw;
    int64_t stock_pl1_uw;
    int64_t stock_pl2_uw;
    int64_t pl1_uw;
    int64_t pl1_time_us;
    int64_t pl2_uw;
    int64_t pl2_time_us;
    int64_t pl4_uw;
    uint64_t energy_uj;
    uint64_t max_energy_range_uj;
} pc_rapl_zone;

typedef struct {
    pc_rapl_zone zones[PC_RAPL_MAX_ZONES];
    int count;
    int energy_idx;
} pc_rapl_system;

int pc_rapl_scan(const pc_paths *p, pc_rapl_system *sys);
bool pc_rapl_find_package(const pc_paths *p, pc_rapl_zone *z);
bool pc_rapl_refresh(const pc_paths *p, pc_rapl_zone *z);
bool pc_rapl_apply_cap(const pc_paths *p, pc_rapl_system *sys, double watts, int64_t *applied_uw);
bool pc_rapl_restore_stock(const pc_paths *p, pc_rapl_system *sys, int64_t pl1_uw, int64_t pl2_uw);
bool pc_rapl_system_bounds(const pc_rapl_system *sys, int64_t *min_uw, int64_t *max_uw);
bool pc_rapl_enforce_ceiling(const pc_paths *p, pc_rapl_system *sys, int64_t ceiling_uw,
                             int64_t *applied_uw, int *preserved);
bool pc_rapl_check_drift(const pc_paths *p, pc_rapl_system *sys, int64_t expected_uw);
bool pc_rapl_capture_stock_pl4(const pc_paths *p, pc_rapl_zone *z, int64_t *orig_pl4_uw);
bool pc_rapl_bounds(const pc_rapl_zone *z, int64_t *min_uw, int64_t *max_uw);
void pc_rapl_backend_summary(const pc_rapl_system *sys, char *buf, size_t bufsz);
const char *pc_rapl_verify_str(pc_rapl_verify v);
double pc_rapl_max_watts(const pc_rapl_zone *z);
double pc_rapl_min_watts(const pc_rapl_zone *z);

double pc_energy_power_w(uint64_t prev_uj, uint64_t cur_uj, uint64_t max_range_uj, double dt_s);

typedef struct {
    char name[64];
    char path[PC_PATH_MAX];
    char driver[64];
    char governor[64];
    char epp[64];
    int64_t cur_khz;
    int64_t min_khz;
    int64_t max_khz;
    int64_t cinfo_min_khz;
    int64_t cinfo_max_khz;
} pc_policy;

int pc_cpu_policies(const pc_paths *p, pc_policy *out, int max);
bool pc_cpu_set_no_turbo(const pc_paths *p, bool turbo_on);
bool pc_cpu_set_hwp_dynamic_boost(const pc_paths *p, bool on);
bool pc_cpu_set_boost(const pc_paths *p, bool on);
bool pc_cpu_set_governor(const pc_paths *p, const char *gov);
bool pc_cpu_set_epp(const pc_paths *p, const char *epp);
bool pc_cpu_apply_min_floor(const pc_paths *p, int64_t target_khz);
int pc_cpu_avg_freq_mhz(const pc_paths *p);
int pc_cpu_peak_freq_mhz(const pc_paths *p);

typedef struct {
    char chip[128];
    char label[128];
    double temp_c;
} pc_sensor;

int pc_thermal_sensors(const pc_paths *p, pc_sensor *out, int max);
bool pc_thermal_package_temp(const pc_paths *p, double *out);
bool pc_thermal_nvme_max_temp(const pc_paths *p, double *out);
int pc_thermal_fan_rpms(const pc_paths *p, int64_t *out, int max);

typedef struct {
    char addr[64];
    uint32_t vendor;
    char runtime_status[64];
    bool present;
} pc_gpu;

typedef enum {
    PC_GPU_POWER_OK = 0,
    PC_GPU_POWER_D3COLD,
    PC_GPU_POWER_UNAVAILABLE
} pc_gpu_power_state;

int pc_gpu_discover(const pc_paths *p, pc_gpu *out, int max);
pc_gpu_power_state pc_gpu_d3cold_state(const pc_paths *p, const pc_gpu *g);
bool pc_gpu_filter_power(double watts, double *out);
pc_gpu_power_state pc_gpu_read_power(const pc_paths *p, const pc_gpu *g, double *watts);

typedef enum {
    PC_MODE_FULL = 0,
    PC_MODE_READONLY
} pc_mode;

pc_mode pc_capability_mode(const pc_paths *p);

bool pc_state_save(const pc_paths *p, int64_t limit_uw, int64_t orig_pl4_uw,
                   int64_t orig_pl1_uw, int64_t orig_pl2_uw);
bool pc_state_load(const pc_paths *p, int64_t *limit_uw, int64_t *orig_pl4_uw,
                   int64_t *orig_pl1_uw, int64_t *orig_pl2_uw);
const char *pc_state_file(const pc_paths *p, char *buf, size_t bufsz);

char *pc_diag_report(const pc_paths *p, const char *display_backend);

#endif
