#ifndef RD_F3_NATIVE_H
#define RD_F3_NATIVE_H
#include <stdio.h>
#include "f3.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    unsigned hooked;          /* entries installed */
    unsigned long long calls, bailouts, mmio_dirty_bailouts;
    unsigned long long verified, mismatches;
    unsigned long long native_cycles;   /* interpreter cycles replaced by native calls (needs a profile) */
} f3_native_stats_t;

/* Install the instruction hook on the main CPU. Call after f3_init / m68k init. */
void f3_native_enable(f3_machine_t *m, int verify);
void f3_native_trace_enable(f3_machine_t *m);   /* RD_CALLTRACE: per-frame entry counts */
void f3_native_trace_frame(void);
void f3_native_set_filter(const uint32_t *only, unsigned n_only, const uint32_t *skip, unsigned n_skip);
int  f3_native_verify_pending(void);   /* a verified call is still running in the interpreter */
void f3_native_stats(f3_native_stats_t *out);
/* Profile: one line per entry "ADDR\tSTATUS\tAVG_CYCLES" (STATUS = clean | dirty). Written after a verify run;
   loaded for normal runs so that dirty entries are not hooked and native calls charge their cycle cost. */
int  f3_native_profile_save(const char *path);
int  f3_native_profile_load(const char *path);
int  f3_native_profile_load_string(const char *text);   /* returns entries read */
extern const char rd_native_profile_text[];            /* profile embedded at build time */
void f3_native_report(void *file);   /* FILE*, prints per-entry stats */
#ifdef __cplusplus
}
#endif
#endif
