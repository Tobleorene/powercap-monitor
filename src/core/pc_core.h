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
    PC_RAPL_VERIFY_DRIFT_DETECTED,
    PC_RAPL_VERIFY_AMBIGUOUS,
    PC_RAPL_VERIFY_UNAVAILABLE
} pc_rapl_verify;

/* Zone classification (Q3-03): a package zone is either a required control
 * backend, positively telemetry-only (no constraint attributes at all),
 * ambiguous (control attributes exist but constraint names cannot be
 * resolved uniquely), or unavailable (control-shaped but not writable).
 * Anything that is not positively telemetry-only stays in the required set;
 * it must never silently disappear from enforcement. */
typedef enum {
    PC_ZONE_TELEMETRY_ONLY = 0,
    PC_ZONE_REQUIRED,
    PC_ZONE_AMBIGUOUS,
    PC_ZONE_UNAVAILABLE
} pc_zone_role;

/* Bounds provenance (Q3-04): firmware-advertised bounds come from
 * constraint_*_min/max_power_uw; observed defaults (persisted stock PL1/PL2)
 * are NOT proof of a supported sustained PL1 ceiling and never override a
 * firmware-advertised ceiling; unknown means we refuse to claim bounds. */
typedef enum {
    PC_BOUNDS_UNKNOWN = 0,
    PC_BOUNDS_FIRMWARE,
    PC_BOUNDS_OBSERVED
} pc_bounds_src;

typedef struct {
    int64_t min_uw;
    int64_t max_uw;
    pc_bounds_src min_src;
    pc_bounds_src max_src;
} pc_bounds;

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
    pc_zone_role role;
    pc_rapl_verify verify;
    /* R4-01: every reading carries its own validity flag; refresh invalidates
     * all of them BEFORE re-reading, so a failed read can never leave a stale
     * value behind that write decisions could mistake for fresh */
    bool pl1_valid;
    bool pl2_valid;
    bool pl4_valid;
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
/* Ex variants report partial application explicitly: sequential sysfs writes
 * are not atomic, so a write can fail after preflight passed (access(W_OK)
 * cannot guarantee the kernel write). *partial is set when at least one
 * attribute was written but the result is not a clean full application. */
bool pc_rapl_apply_cap_ex(const pc_paths *p, pc_rapl_system *sys, double watts,
                          int64_t *applied_uw, bool *partial);
bool pc_rapl_restore_stock(const pc_paths *p, pc_rapl_system *sys, int64_t pl1_uw, int64_t pl2_uw);
/* R4-04: RestoreStock uses the same complete required-set preflight as
 * SetLimit (present, unambiguous, writable, known stock, known bounds) before
 * any write; *partial reports writes that happened without a clean result. */
bool pc_rapl_restore_stock_ex(const pc_paths *p, pc_rapl_system *sys, int64_t pl1_uw,
                              int64_t pl2_uw, bool *partial);
bool pc_rapl_system_bounds(const pc_rapl_system *sys, int64_t *min_uw, int64_t *max_uw);
bool pc_rapl_enforce_ceiling(const pc_paths *p, pc_rapl_system *sys, int64_t ceiling_uw,
                             int64_t *applied_uw, int *preserved);
/* Automatic enforcement (watchdog/startup/resume): the ceiling is an upper
 * bound only. Each constraint attribute is handled independently: a valid
 * lower current limit is preserved (never raised, no write), an
 * already-compliant attribute is not rewritten, only values above the
 * ceiling are lowered. Unreadable/uncertain readings and ambiguous zones are
 * refused without writes. A ceiling below the supported minimum is reported
 * as inability to enforce, never clamped upward. */
bool pc_rapl_enforce_ceiling_ex(const pc_paths *p, pc_rapl_system *sys, int64_t ceiling_uw,
                                int64_t *applied_uw, int *preserved, bool *partial);
/* Drift = a required zone's limit was RAISED above the enforced ceiling.
 * Persistent lower external limits are compliant, not drift. */
bool pc_rapl_check_drift(const pc_paths *p, pc_rapl_system *sys, int64_t expected_uw);
bool pc_rapl_capture_stock_pl4(const pc_paths *p, pc_rapl_zone *z, int64_t *orig_pl4_uw);
bool pc_rapl_bounds(const pc_rapl_zone *z, int64_t *min_uw, int64_t *max_uw);
bool pc_rapl_bounds_ex(const pc_rapl_zone *z, pc_bounds *b);
bool pc_rapl_system_bounds_ex(const pc_rapl_system *sys, pc_bounds *b);
bool pc_zone_required(const pc_rapl_zone *z);
int pc_rapl_system_required(const pc_rapl_system *sys);
long pc_rapl_write_count(void);
void pc_rapl_write_count_reset(void);
void pc_rapl_backend_summary(const pc_rapl_system *sys, char *buf, size_t bufsz);
const char *pc_rapl_verify_str(pc_rapl_verify v);
double pc_rapl_max_watts(const pc_rapl_zone *z);
double pc_rapl_min_watts(const pc_rapl_zone *z);

double pc_energy_power_w(uint64_t prev_uj, uint64_t cur_uj, uint64_t max_range_uj, double dt_s);

/* Persistent energy-delta sample for package power (Q3-05). Reset when the
 * source zone disappears or the counter range changes; a stale sample must
 * never be displayed. */
typedef struct {
    uint64_t prev_uj;
    uint64_t range_uj;
    int zone_idx;
    char src_dir[PC_PATH_MAX]; /* R4-05: stable source identity (sysfs path), not array slot */
    double prev_ts;
    bool primed;
    bool valid;
    double power_w;
} pc_power_sample;
void pc_power_sample_init(pc_power_sample *s);
void pc_power_sample_reset(pc_power_sample *s);
void pc_power_sample_update(pc_power_sample *s, const pc_rapl_system *sys, double now_s);

/* Truthful fresh status (Q3-02): derived from valid fresh readings of BOTH
 * constraints in every required zone. ceiling_uw==0 means no active cap.
 * The configured ceiling is kept separate from the observed per-zone limits;
 * effective_uw is the observed binding PL1 (0 when unknown). */
typedef struct {
    bool scan_ok;
    bool have_limit;
    int64_t ceiling_uw;
    int64_t last_applied_uw;
    int required;
    int verified;
    int external;
    bool partial;
    bool enforcing;
    pc_rapl_verify worst;
    int64_t effective_uw;
    bool have_zone;
    double pl1_w;
    double pl2_w;
    double pl4_w;
    bool bounds_ok;
    pc_bounds bounds;
    char backend[160];
    char zonestat[512];
} pc_status;
bool pc_status_compute(const pc_rapl_system *sys, bool scan_ok, int64_t ceiling_uw,
                       int64_t last_applied_uw, pc_status *out);
/* R4-02: like pc_status_compute, but missing_ids lists known required zone
 * identities (sysfs entry basenames) that were absent from this scan; they
 * stay in the required set as "unavailable" so a temporarily missing
 * backend can never shrink RequiredZones or claim full enforcement. */
bool pc_status_compute_inv(const pc_rapl_system *sys, bool scan_ok, int64_t ceiling_uw,
                           int64_t last_applied_uw, const char *const *missing_ids,
                           int n_missing, pc_status *out);

/* Per-zone stock persistence keyed by stable zone identity (sysfs entry
 * basename, e.g. "intel-rapl:0") (Q3-04). */
typedef struct {
    char id[PC_NAME_MAX];
    int64_t pl1_uw;
    int64_t pl2_uw;
} pc_zone_stock;
bool pc_state_save_zones(const pc_paths *p, int64_t limit_uw, int64_t orig_pl4_uw,
                         const pc_zone_stock *zones, int n);
bool pc_state_load_zones(const pc_paths *p, int64_t *limit_uw, int64_t *orig_pl4_uw,
                         pc_zone_stock *zones, int max, int *n);
int pc_stock_capture(const pc_paths *p, const pc_rapl_system *sys, pc_zone_stock *out, int max);
void pc_stock_merge(pc_zone_stock *zones, int n, const pc_zone_stock *persisted, int pn);
int pc_stock_merge_offline(pc_zone_stock *zones, int n, int max,
                           const pc_zone_stock *persisted, int pn);
const pc_zone_stock *pc_stock_find(const pc_zone_stock *zones, int n, const char *id);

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
