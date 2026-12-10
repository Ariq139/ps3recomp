/* spu_workload.c — SPU workload / task dispatch registry (see spu_workload.h).
 *
 * Maps a registered SPU image (by the project's 64-bit FNV-1a-style content
 * fingerprint) to its
 * pre-lifted native entry, loads the image into a 256 KB local store, and runs
 * it with the SPURS task ABI. cellSpurs's AddWorkload/CreateTask call
 * spu_workload_dispatch(); the registry is populated by the title's lifted set.
 */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "spu_workload.h"
#include "spu_job_profile.h"
#include "spu_image_fingerprint_tls.h"
#include "spu_immutable_fingerprint.h"
#include "spu_native_jobs_xrd.h"
#include "spu_job_capture.h"
#include "spu_masked_hash.h"
#include "spu_lifted_job.h"   /* spu_run_lifted_job */
#include "../ps3_log.h"      /* ps3_log_verbose */
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <stdatomic.h>
#include "ps3emu/log_first.h"
#include "ps3emu/ps3_env_once.h"   /* ps3_env_once: each switch looked up once */
#include "ps3emu/ps3_ftrace.h"
#include "ps3emu/ps3_host_sched.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <errno.h>
#include <unistd.h>
#include "../platform/win32_compat.h"   /* LONG, InterlockedExchange, Sleep */
#endif
#include "spu_task_pool.h"              /* PS3RECOMP_SPU_TASK_POOL */
#include "ps3emu/thread_name.h"

static void spu_workload_report_miss(const char* path, uint64_t fp, uint32_t size,
                                     uint32_t owner_ea);   /* below */

/* Launch setting, immutable for all lock/unlock pairs. Use the same
 * existing critical sections and ordering; do not change guest waits. */
static int spu_host_blocking_locks(void)
{
    static atomic_int mode=ATOMIC_VAR_INIT(-1);
    int n=atomic_load_explicit(&mode,memory_order_relaxed);
    if(n<0){
        const char* e=getenv("SPU_HOST_BLOCKING_LOCKS");
        n=e&&!strcmp(e,"1");
        atomic_store_explicit(&mode,n,memory_order_relaxed);
    }
    return n;
}

#include "../platform/mingw_timespec_get.h"   /* timespec_get on msvcrt MinGW (after windows.h) */

/* Set by the MFC DMA engine (spu_dma.h) when the cri task (image 22) issues a
 * real video-payload GET (>256B from a non-context EA) = it actually decoded,
 * as opposed to the 64-byte context handshake DMAs. The dispatcher's
 * YDKJ_CRI_RESUME poll-loop watches this to know real work arrived. */
int g_cri_video_dma = 0;

/* ---- fingerprint ------------------------------------------------------- */

uint64_t spu_workload_fingerprint(const void* data, size_t n)
{
    const uint8_t* p = (const uint8_t*)data;
    /* Preserve the project's legacy seed. The standard FNV-1a-64 offset basis
     * is 14695981039346656037; changing this value requires regenerating every
     * SPU registration table. */
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;                     /* FNV prime */
    }
    return h;
}

/* ---- registry ---------------------------------------------------------- */

/* SPU_JOB_AUDIT=<file>: preserve every distinct dispatch/result combination.
 * Unlike the console throttle, new fingerprints never disappear after the
 * first 32 misses. This covers job dispatch, not task/overlay execution. */
static void spu_job_audit(uint64_t fp, uint32_t size, int image_id, int result)
{
    typedef struct AuditSeen {
        struct AuditSeen* next;
        uint64_t fp;
        uint32_t size;
        int image_id, result;
    } AuditSeen;
    static atomic_flag lock = ATOMIC_FLAG_INIT;
    static atomic_int configured;
    static const char* path;
    static AuditSeen* seen;
    static FILE* file;
    if (atomic_load_explicit(&configured, memory_order_acquire) && !path) return;
    while (atomic_flag_test_and_set_explicit(&lock, memory_order_acquire)) { }
    if (!atomic_load_explicit(&configured, memory_order_relaxed)) {
        path = getenv("SPU_JOB_AUDIT");
        if (path && !*path) path = NULL;
        if (path) {
            file = fopen(path, "w");
            if (file) fputs("fingerprint,size,image,result\n", file);
            else fprintf(stderr, "[spu-audit] cannot open %s\n", path);
        }
        atomic_store_explicit(&configured, 1, memory_order_release);
    }
    if (file) {
        AuditSeen* e;
        for (e = seen; e; e = e->next)
            if (e->fp == fp && e->size == size &&
                e->image_id == image_id && e->result == result) break;
        if (!e) {
            fprintf(file, "%016llX,%u,%d,%s\n", (unsigned long long)fp,
                    size, image_id, result > 0 ? "completed" :
                    result == 0 ? "missing" : "failed");
            fflush(file);
            e = (AuditSeen*)malloc(sizeof(*e));
            if (e) {
                e->fp = fp; e->size = size; e->image_id = image_id;
                e->result = result; e->next = seen; seen = e;
            }
        }
    }
    atomic_flag_clear_explicit(&lock, memory_order_release);
}

/* Runtime job images are dynamic: archives may be compressed/encrypted and
 * some workloads assemble overlays before dispatch. Capture is enabled by
 * default; SPU_DUMP_JOB_IMAGES=0 disables it and a path value selects another
 * directory. Each distinct dispatched image is retained in the shared cache. SPU_DUMP_MISS uses the same
 * uncapped writer for unknown-only captures. */
typedef struct SpuDumpSeen {
    struct SpuDumpSeen* next;
    uint64_t fingerprint;
    uint64_t directory_hash;
    uint32_t size;
} SpuDumpSeen;

#define SPU_DUMP_SEEN_BUCKETS 1024u
static SpuDumpSeen* s_spu_dump_seen[SPU_DUMP_SEEN_BUCKETS];
static atomic_flag s_spu_dump_lock = ATOMIC_FLAG_INIT;
static atomic_flag s_spu_dump_dir_lock = ATOMIC_FLAG_INIT;
static atomic_uint s_spu_dump_temp_sequence;
static atomic_int s_spu_dump_dir_configured;
static char s_spu_dump_dir[512];
static int s_spu_dump_dir_enabled;

static void spu_job_dump_mkdirs(char* path)
{
    if (!path || !*path) return;
    const size_t prefix = strlen(path) >= 3 && path[1] == ':' ? 3 : 0;
    for (char* p = path + prefix; *p; ++p) {
        if (*p != '/' && *p != '\\') continue;
        char saved = *p;
        *p = '\0';
#ifdef _WIN32
        if (*path) CreateDirectoryA(path, NULL);
#else
        if (*path) mkdir(path, 0755);
#endif
        *p = saved;
    }
#ifdef _WIN32
    CreateDirectoryA(path, NULL);
#else
    mkdir(path, 0755);
#endif
}

static const char* spu_job_dump_directory(void)
{
    if (atomic_load_explicit(&s_spu_dump_dir_configured, memory_order_acquire))
        return s_spu_dump_dir_enabled ? s_spu_dump_dir : NULL;
    while (atomic_flag_test_and_set_explicit(&s_spu_dump_dir_lock,
                                              memory_order_acquire)) { }
    if (!atomic_load_explicit(&s_spu_dump_dir_configured, memory_order_relaxed)) {
        const char* setting = getenv("SPU_DUMP_JOB_IMAGES");
        if (!setting || !*setting) setting = "1";
        if (setting && *setting && strcmp(setting, "0") &&
            strcmp(setting, "false")) {
            if (!strcmp(setting, "1") || !strcmp(setting, "true")) {
                const char* cache = getenv("PS3RECOMP_CACHE_DIR");
                if (cache && *cache) {
#ifdef _WIN32
                    snprintf(s_spu_dump_dir, sizeof(s_spu_dump_dir),
                             "%s\\spu_jobs", cache);
#else
                    snprintf(s_spu_dump_dir, sizeof(s_spu_dump_dir),
                             "%s/spu_jobs", cache);
#endif
                } else {
#ifdef _WIN32
                    char local[MAX_PATH] = {0};
                    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", local,
                                                       (DWORD)sizeof(local));
                    if (!n || n >= sizeof(local)) {
                        n = GetTempPathA((DWORD)sizeof(local), local);
                        if (n && n < sizeof(local) &&
                            (local[n - 1] == '\\' || local[n - 1] == '/'))
                            local[n - 1] = '\0';
                    }
                    if (n && n < sizeof(local))
                        snprintf(s_spu_dump_dir, sizeof(s_spu_dump_dir),
                                 "%s\\ps3recomp\\cache\\spu_jobs", local);
#else
                    const char* cache = getenv("XDG_CACHE_HOME");
                    const char* home = getenv("HOME");
                    if (cache && *cache)
                        snprintf(s_spu_dump_dir, sizeof(s_spu_dump_dir),
                                 "%s/ps3recomp/cache/spu_jobs", cache);
                    else if (home && *home)
                        snprintf(s_spu_dump_dir, sizeof(s_spu_dump_dir),
                                 "%s/.cache/ps3recomp/cache/spu_jobs", home);
#endif
                }
            } else {
                snprintf(s_spu_dump_dir, sizeof(s_spu_dump_dir), "%s", setting);
            }
            s_spu_dump_dir_enabled = s_spu_dump_dir[0] != '\0';
            if (s_spu_dump_dir_enabled) spu_job_dump_mkdirs(s_spu_dump_dir);
        }
        atomic_store_explicit(&s_spu_dump_dir_configured, 1, memory_order_release);
    }
    atomic_flag_clear_explicit(&s_spu_dump_dir_lock, memory_order_release);
    return s_spu_dump_dir_enabled ? s_spu_dump_dir : NULL;
}

static int spu_dump_file_matches(const char* path, const uint8_t* image,
                                 uint32_t image_size)
{
    FILE* file = fopen(path, "rb");
    if (!file) return 0;
    int matches = 1;
    uint8_t chunk[4096];
    uint32_t offset = 0;
    while (offset < image_size) {
        size_t want = image_size - offset;
        if (want > sizeof(chunk)) want = sizeof(chunk);
        size_t got = fread(chunk, 1, want, file);
        if (got != want || memcmp(chunk, image + offset, want) != 0) {
            matches = 0;
            break;
        }
        offset += (uint32_t)got;
    }
    if (matches && fgetc(file) != EOF) matches = 0;
    fclose(file);
    return matches;
}

static void spu_dump_seen_remove(unsigned bucket, SpuDumpSeen* entry)
{
    while (atomic_flag_test_and_set_explicit(&s_spu_dump_lock,
                                              memory_order_acquire)) { }
    SpuDumpSeen** link = &s_spu_dump_seen[bucket];
    while (*link && *link != entry) link = &(*link)->next;
    if (*link) {
        *link = entry->next;
        free(entry);
    }
    atomic_flag_clear_explicit(&s_spu_dump_lock, memory_order_release);
}

static void spu_dump_job_image(const char* dir, uint64_t fingerprint,
                               const uint8_t* image, uint32_t image_size)
{
    if (!dir || !*dir || !image || !image_size) return;
    char directory[768];
    snprintf(directory, sizeof(directory), "%s", dir);
    dir = directory;
    uint64_t directory_hash = spu_workload_fingerprint(dir, strlen(dir));
    unsigned bucket = (unsigned)(fingerprint ^ (fingerprint >> 32) ^
                                 directory_hash ^ image_size) % SPU_DUMP_SEEN_BUCKETS;
    while (atomic_flag_test_and_set_explicit(&s_spu_dump_lock,
                                              memory_order_acquire)) { }
    for (SpuDumpSeen* e = s_spu_dump_seen[bucket]; e; e = e->next) {
        if (e->fingerprint == fingerprint && e->directory_hash == directory_hash &&
            e->size == image_size) {
            atomic_flag_clear_explicit(&s_spu_dump_lock, memory_order_release);
            return;
        }
    }
    SpuDumpSeen* seen = (SpuDumpSeen*)malloc(sizeof(*seen));
    if (!seen) {
        atomic_flag_clear_explicit(&s_spu_dump_lock, memory_order_release);
        return;
    }
    seen->fingerprint = fingerprint;
    seen->directory_hash = directory_hash;
    seen->size = image_size;
    seen->next = s_spu_dump_seen[bucket];
    s_spu_dump_seen[bucket] = seen;
    atomic_flag_clear_explicit(&s_spu_dump_lock, memory_order_release);

    spu_job_dump_mkdirs(directory);

    char path[768], temp[832];
    unsigned collision = 0;
    for (;;) {
        if (!collision)
            snprintf(path, sizeof(path), "%s/spujob_%016llX_%u.bin", dir,
                     (unsigned long long)fingerprint, image_size);
        else
            snprintf(path, sizeof(path), "%s/spujob_%016llX_%u_c%u.bin", dir,
                     (unsigned long long)fingerprint, image_size, collision);
        if (spu_dump_file_matches(path, image, image_size)) return;
        FILE* exists = fopen(path, "rb");
        if (!exists) break;
        fclose(exists);
        if (++collision == 1000) return;
    }
#ifdef _WIN32
    const unsigned long process_id = (unsigned long)GetCurrentProcessId();
#else
    const unsigned long process_id = (unsigned long)getpid();
#endif
    const unsigned sequence = atomic_fetch_add_explicit(&s_spu_dump_temp_sequence,
                                  1u, memory_order_relaxed);
    snprintf(temp, sizeof(temp), "%s.tmp.%lu.%u", path, process_id, sequence);
    FILE* file = fopen(temp, "wb");
    if (!file) { spu_dump_seen_remove(bucket, seen); return; }
    int ok = fwrite(image, 1, image_size, file) == image_size &&
             fflush(file) == 0;
    if (fclose(file) != 0) ok = 0;
#ifdef _WIN32
    if (ok) ok = MoveFileExA(temp, path,
             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileA(temp);
#else
    if (ok) ok = rename(temp, path) == 0;
    if (!ok) remove(temp);
#endif
    if (ok)
        fprintf(stderr, "[spu-capture] saved %s (%u bytes)\n", path, image_size);
    else {
        spu_dump_seen_remove(bucket, seen);
        fprintf(stderr, "[spu-capture] could not write %s\n", path);
    }
}

/* LOCAL PATCH (spurs_test 2026-10-28): default 256 -> 4096. The SPU Test
 * benchmark patches a task counter into each of its 1024 per-task image
 * copies, so the title registers 1024 fingerprints for ONE lifted image plus
 * the normal set. 256 silently dropped the rest (registry reports "full").
 * Setting the define from the port's CMakeLists does not work: source-file
 * properties are directory-scoped and the runtime target lives in the SDK
 * subdirectory, so the default here is the only reliable knob. */
#ifndef SPU_WORKLOAD_MAX
#define SPU_WORKLOAD_MAX 4096
#endif

typedef struct {
    uint64_t            fp;
    spu_lifted_entry_fn fn;
    int                 image_id;
    const char*         name;
    spu_job_abi         job_abi;
    /* Masked registrations only (var_len != 0): the image is `size` bytes and
     * its fingerprint takes [var_off, var_off + var_len) as zero. */
    uint32_t            size, var_off, var_len;
} spu_workload_entry;

static spu_workload_entry s_registry[SPU_WORKLOAD_MAX];
static unsigned           s_registry_count = 0;
/* Registration is a setup/quiescent operation, as for the existing registry.
 * Epoch zero permanently disables caching on saturation. Entries retain their
 * positions, and cached hits read the current fn/image/ABI, not stale copies. */
static uint32_t s_job_dispatch_epoch = 1u;
static void spu_job_dispatch_epoch_bump(void)
{
    if (s_job_dispatch_epoch) ++s_job_dispatch_epoch;
}

/* Exact fingerprints are unique by registration contract. Keep the existing
 * array in registration order for image-id and masked matching; this index
 * stores array positions plus one (zero is empty, including for fp == 0).
 * Registration/ABI setup happens before dispatch, as with the original
 * registry. No allocation, deletion or per-dispatch mutation is needed. */
#define SPU_WORKLOAD_INDEX_SLOTS (2u * SPU_WORKLOAD_MAX)
static unsigned s_registry_index[SPU_WORKLOAD_INDEX_SLOTS];

static unsigned spu_workload_bucket(uint64_t fp)
{
    uint32_t h = (uint32_t)fp ^ (uint32_t)(fp >> 32);
    h ^= h >> 16;
    h *= UINT32_C(0x7feb352d);
    h ^= h >> 15;
    return h % SPU_WORKLOAD_INDEX_SLOTS;
}

/* At most SPU_WORKLOAD_MAX entries occupy the double-capacity table, so a
 * vacant slot always exists. Compare the full original fingerprint on hits. */
static unsigned spu_workload_index_slot(uint64_t fp)
{
    unsigned slot = spu_workload_bucket(fp);
    while (s_registry_index[slot] &&
           s_registry[s_registry_index[slot] - 1u].fp != fp) {
        if (++slot == SPU_WORKLOAD_INDEX_SLOTS) slot = 0;
    }
    return slot;
}

static spu_workload_entry* spu_workload_find_exact(uint64_t fp)
{
    const unsigned entry = s_registry_index[spu_workload_index_slot(fp)];
    return entry ? &s_registry[entry - 1u] : NULL;
}

typedef struct {
    const uint8_t* bytes;
    uint32_t size;
    spu_lifted_entry_fn fn;
    int image_id;
    const char* name;
    spu_job_abi job_abi;
} spu_raw_region;
static spu_raw_region s_raw_regions[SPU_WORKLOAD_MAX];
static unsigned s_raw_region_count;

void spu_workload_register_raw_region(const uint8_t* bytes, uint32_t size,
                                     spu_lifted_entry_fn fn, int image_id,
                                     const char* name)
{
    if (!bytes || !fn || size < 64 || size > SPU_LS_SIZE) return;
    for (unsigned i = 0; i < s_raw_region_count; ++i)
        if (s_raw_regions[i].image_id == image_id) return;
    if (s_raw_region_count >= SPU_WORKLOAD_MAX) {
        fprintf(stderr, "[spu_workload] raw-region registry full; dropping '%s'\n",
                name ? name : "?");
        return;
    }
    spu_raw_region* r = &s_raw_regions[s_raw_region_count++];
    r->bytes = bytes; r->size = size; r->fn = fn;
    r->image_id = image_id; r->name = name;
    memset(&r->job_abi, 0, sizeof(r->job_abi));
    r->job_abi.context_tag = 20u;
    spu_job_dispatch_epoch_bump();
}

void spu_workload_set_raw_region_context2(int image_id, uint32_t tag)
{
    if (tag > 31u) return;
    const spu_job_abi abi = {
        SPU_JOB_ABI_CONTEXT2 | SPU_JOB_ABI_KERNEL_CONTEXT,
        tag, 0u, 0u, 0x3FF10u
    };
    spu_workload_set_raw_region_job_abi(image_id, &abi);
}

static int spu_job_abi_valid(const spu_job_abi* abi)
{
    const uint32_t valid_flags = SPU_JOB_ABI_CONTEXT2 | SPU_JOB_ABI_KERNEL_CONTEXT;
    if (!abi || (abi->flags & ~valid_flags) || abi->context_tag > 31u ||
        abi->manager_interface_ls > SPU_LS_SIZE - 4u ||
        abi->manager_entry_slot_ls > SPU_LS_SIZE - 4u ||
        abi->manager_entry_ls >= SPU_LS_SIZE)
        return 0;
    if ((abi->manager_interface_ls || abi->manager_entry_slot_ls ||
         abi->manager_entry_ls) && !(abi->flags & SPU_JOB_ABI_CONTEXT2))
        return 0;
    return 1;
}

void spu_workload_set_raw_region_job_abi(int image_id, const spu_job_abi* abi)
{
    if (!spu_job_abi_valid(abi)) return;
    for (unsigned i = 0; i < s_raw_region_count; ++i)
        if (s_raw_regions[i].image_id == image_id) {
            s_raw_regions[i].job_abi = *abi;
            return;
        }
}

int spu_workload_job_uses_context2(int image_id)
{
    for (unsigned i = 0; i < s_raw_region_count; ++i)
        if (s_raw_regions[i].image_id == image_id)
            return (s_raw_regions[i].job_abi.flags & SPU_JOB_ABI_CONTEXT2) != 0;
    return 0;
}

static spu_lifted_entry_fn find_raw_region(const uint8_t* bytes, uint32_t size,
                                          int* image_id,
                                          spu_job_abi* job_abi_out, unsigned* slot_out)
{
    static atomic_uint reported[SPU_WORKLOAD_MAX];
    if (size < 64) return NULL;
    for (unsigned i = 0; i < s_raw_region_count; ++i) {
        const spu_raw_region* r = &s_raw_regions[i];
        if (size <= r->size && !memcmp(bytes, r->bytes, 16) &&
            !memcmp(bytes, r->bytes, size)) {
            *image_id = r->image_id;
            if (job_abi_out) *job_abi_out = r->job_abi;
            if (slot_out) *slot_out = i;
            if (getenv("SPU_IMAGE_MATCH_TRACE") &&
                !atomic_exchange_explicit(&reported[i], 1, memory_order_relaxed))
                fprintf(stderr, "[SPU] raw-region match image=%d size=%u name='%s'\n",
                        r->image_id, size, r->name ? r->name : "?");
            return r->fn;
        }
    }
    return NULL;
}

void spu_workload_register_img(uint64_t fingerprint, spu_lifted_entry_fn fn,
                               int image_id, const char* name)
{
    if (!fn) return;
    if (getenv("SPU_IMAGE_MATCH_TRACE"))
        fprintf(stderr, "[SPU] workload-register fp=0x%016llX image_id=%d name=\"%s\"\n",
                (unsigned long long)fingerprint, image_id, name ? name : "?");
    const unsigned slot = spu_workload_index_slot(fingerprint);
    if (s_registry_index[slot]) {     /* idempotent on fingerprint */
        spu_workload_entry* e = &s_registry[s_registry_index[slot] - 1u];
        e->fn       = fn;
        e->image_id = image_id;
        e->name     = name;
        return;
    }
    if (s_registry_count >= SPU_WORKLOAD_MAX) {
        fprintf(stderr, "[spu_workload] registry full (%u); dropping '%s'\n",
                SPU_WORKLOAD_MAX, name ? name : "?");
        return;
    }
    s_registry[s_registry_count].fp       = fingerprint;
    s_registry[s_registry_count].fn       = fn;
    s_registry[s_registry_count].image_id = image_id;
    s_registry[s_registry_count].name     = name;
    memset(&s_registry[s_registry_count].job_abi, 0,
           sizeof(s_registry[s_registry_count].job_abi));
    s_registry[s_registry_count].job_abi.context_tag = 20u;
    s_registry_index[slot] = ++s_registry_count;
    spu_job_dispatch_epoch_bump();
}

void spu_workload_set_job_context_tag(uint64_t fingerprint, uint32_t value)
{
    if (value > 31u) return;
    spu_workload_entry* e = spu_workload_find_exact(fingerprint);
    if (e) e->job_abi.context_tag = value;
}

void spu_workload_set_job_abi(uint64_t fingerprint, const spu_job_abi* abi)
{
    if (!spu_job_abi_valid(abi)) return;
    spu_workload_entry* e = spu_workload_find_exact(fingerprint);
    if (e) e->job_abi = *abi;
}

int spu_workload_get_job_abi(int image_id, spu_job_abi* abi_out)
{
    if (!abi_out) return 0;
    for (unsigned i = 0; i < s_registry_count; ++i)
        if (s_registry[i].image_id == image_id) {
            *abi_out = s_registry[i].job_abi;
            return 1;
        }
    for (unsigned i = 0; i < s_raw_region_count; ++i)
        if (s_raw_regions[i].image_id == image_id) {
            *abi_out = s_raw_regions[i].job_abi;
            return 1;
        }
    memset(abi_out, 0, sizeof(*abi_out));
    abi_out->context_tag = 20u;
    return 0;
}

uint32_t spu_workload_job_context_tag(int image_id)
{
    for (unsigned i = 0; i < s_registry_count; ++i)
        if (s_registry[i].image_id == image_id)
            return s_registry[i].job_abi.context_tag;
    for (unsigned i = 0; i < s_raw_region_count; ++i)
        if (s_raw_regions[i].image_id == image_id)
            return s_raw_regions[i].job_abi.context_tag;
    return 20u;
}

void spu_workload_register(uint64_t fingerprint, spu_lifted_entry_fn fn,
                           const char* name)
{
    spu_workload_register_img(fingerprint, fn, 0, name);
}

spu_lifted_entry_fn spu_workload_find(uint64_t fingerprint)
{
    const spu_workload_entry* e = spu_workload_find_exact(fingerprint);
    return e ? e->fn : NULL;
}

spu_lifted_entry_fn spu_workload_find_img(uint64_t fingerprint, int* image_id_out)
{
    const spu_workload_entry* e = spu_workload_find_exact(fingerprint);
    if (e) {
        if (image_id_out) *image_id_out = e->image_id;
        if (getenv("SPU_IMAGE_MATCH_TRACE"))
            fprintf(stderr, "[SPU] workload-hit fp=0x%016llX image_id=%d name=\"%s\"\n",
                    (unsigned long long)fingerprint, e->image_id,
                    e->name ? e->name : "?");
        return e->fn;
    }
    if (getenv("SPU_IMAGE_MATCH_TRACE"))
        fprintf(stderr, "[SPU] workload-miss fp=0x%016llX registered=%u\n",
                (unsigned long long)fingerprint, s_registry_count);
    if (image_id_out) *image_id_out = 0;
    return NULL;
}

void spu_workload_register_img_masked(uint64_t fingerprint, spu_lifted_entry_fn fn,
                                      int image_id, const char* name,
                                      uint32_t size, uint32_t var_off,
                                      uint32_t var_len)
{
    if (!fn || !size || !var_len || var_off > size || var_len > size - var_off) {
        fprintf(stderr, "[spu_workload] bad masked registration '%s' "
                        "(size 0x%X, area 0x%X+0x%X)\n",
                name ? name : "?", size, var_off, var_len);
        return;
    }
    spu_workload_register_img(fingerprint, fn, image_id, name);
    spu_workload_entry* e = spu_workload_find_exact(fingerprint);
    if (e) {
        e->size    = size;
        e->var_off = var_off;
        e->var_len = var_len;
    }
}

spu_lifted_entry_fn spu_workload_find_img_masked(const void* data, size_t n,
                                                 uint64_t* fp_out,
                                                 int* image_id_out)
{
    const uint8_t* p = (const uint8_t*)data;
    const char* opt=ps3_env_once("SPU_MASKED_HASH_CACHE");
    const int fast=opt && !strcmp(opt,"1");
    spu_masked_hash_cache cache;
    if (fast) memset(&cache, 0, sizeof(cache));
    for (unsigned i = 0; i < s_registry_count; i++) {
        const spu_workload_entry* e = &s_registry[i];
        if (!e->var_len || e->size != n) continue;
        /* Preserve first registered match, including duplicate geometries. */
        uint64_t h;
        if (fast) h=spu_masked_hash_get(&cache,p,n,e->var_off,e->var_len);
        else {
            h=1469598103934665603ULL;
            for (size_t k=0;k<n;++k) {
                const uint8_t b=(k-e->var_off<e->var_len)?0:p[k];
                h^=b;h*=1099511628211ULL;
            }
        }
        if (h != e->fp) continue;
        if (fp_out) *fp_out = h;
        if (image_id_out) *image_id_out = e->image_id;
        return e->fn;
    }
    if (image_id_out) *image_id_out = 0;
    return NULL;
}

unsigned spu_workload_count(void) { return s_registry_count; }

/* ---- SPU ELF loader (32-bit big-endian) -------------------------------- */

static uint16_t rd_be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t rd_be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

int spu_elf_load_to_ls(const uint8_t* image, size_t image_size, uint8_t* ls, uint32_t* entry_out)
{
    if (!image || !ls || image_size < 0x34) return 0;

    /* ELF ident: 0x7F 'E' 'L' 'F', ELFCLASS32 (1), ELFDATA2MSB (2). */
    if (!(image[0] == 0x7F && image[1] == 'E' && image[2] == 'L' && image[3] == 'F'))
        return 0;
    if (image[4] != 1 /*ELFCLASS32*/ || image[5] != 2 /*ELFDATA2MSB*/)
        return 0;

    uint32_t e_entry     = rd_be32(image + 0x18);
    uint32_t e_phoff     = rd_be32(image + 0x1C);
    uint16_t e_phentsize = rd_be16(image + 0x2A);
    uint16_t e_phnum     = rd_be16(image + 0x2C);
    if (e_phentsize < 0x20) e_phentsize = 0x20;

    for (uint16_t i = 0; i < e_phnum; i++) {
        size_t po = (size_t)e_phoff + (size_t)i * e_phentsize;
        if (po + 0x20 > image_size) break;
        const uint8_t* ph = image + po;

        uint32_t p_type   = rd_be32(ph + 0x00);
        if (p_type != 1 /*PT_LOAD*/) continue;
        uint32_t p_offset = rd_be32(ph + 0x04);
        uint32_t p_vaddr  = rd_be32(ph + 0x08);
        uint32_t p_filesz = rd_be32(ph + 0x10);
        uint32_t p_memsz  = rd_be32(ph + 0x14);

        /* bounds: segment must fit in local store and in the image */
        if ((uint64_t)p_vaddr + p_memsz > SPU_LS_SIZE)            return 0;
        if ((uint64_t)p_offset + p_filesz > image_size)          return 0;

        if (p_filesz) memcpy(ls + p_vaddr, image + p_offset, p_filesz);
        if (p_memsz > p_filesz)
            memset(ls + p_vaddr + p_filesz, 0, p_memsz - p_filesz);
    }
    if (entry_out) *entry_out = e_entry;
    return 1;
}

size_t spu_elf_image_size(const uint8_t* image, size_t max_avail)
{
    if (!image || max_avail < 0x34) return 0;
    if (!(image[0] == 0x7F && image[1] == 'E' && image[2] == 'L' && image[3] == 'F'))
        return 0;
    if (image[4] != 1 || image[5] != 2) return 0;     /* ELFCLASS32, ELFDATA2MSB */

    uint32_t e_phoff     = rd_be32(image + 0x1C);
    uint32_t e_shoff     = rd_be32(image + 0x20);
    uint16_t e_phentsize = rd_be16(image + 0x2A);
    uint16_t e_phnum     = rd_be16(image + 0x2C);
    uint16_t e_shentsize = rd_be16(image + 0x2E);
    uint16_t e_shnum     = rd_be16(image + 0x30);

    uint64_t end = (uint64_t)e_shoff + (uint64_t)e_shnum * e_shentsize;

    for (uint16_t k = 0; k < e_phnum; k++) {           /* program headers */
        size_t po = (size_t)e_phoff + (size_t)k * e_phentsize;
        if (po + 0x14 > max_avail) break;
        uint32_t p_offset = rd_be32(image + po + 0x04);
        uint32_t p_filesz = rd_be32(image + po + 0x10);
        uint64_t e = (uint64_t)p_offset + p_filesz;
        if (e > end) end = e;
    }
    for (uint16_t k = 0; k < e_shnum; k++) {           /* section headers */
        size_t so = (size_t)e_shoff + (size_t)k * e_shentsize;
        if (so + 0x18 > max_avail) break;
        uint32_t sh_type   = rd_be32(image + so + 0x04);
        uint32_t sh_offset = rd_be32(image + so + 0x10);
        uint32_t sh_size   = rd_be32(image + so + 0x14);
        if (sh_type != 8 /*SHT_NOBITS*/) {
            uint64_t e = (uint64_t)sh_offset + sh_size;
            if (e > end) end = e;
        }
    }
    if (end > max_avail) end = max_avail;
    return (size_t)end;
}

/* ---- dispatch ---------------------------------------------------------- */

/* Each dispatch thread retains image snapshots and reuses fingerprints only
 * after a complete byte comparison. Guest address reuse cannot validate a hit. */
static uint64_t spu_workload_fingerprint_cached(const uint8_t* image, size_t n)
{
    if (!image || !n || n > 0x40000u) return spu_workload_fingerprint(image, n);
    spu_image_fingerprint_cache* cache = spu_image_fingerprint_thread_cache();
    return cache ? spu_image_fingerprint_cached(cache, image, n, spu_workload_fingerprint)
                 : spu_workload_fingerprint(image, n);
}


int spu_workload_dispatch(const uint8_t* image, uint32_t image_size,
                          uint32_t args_ea)
{
    if (!image || image_size == 0) return 0;

    uint64_t fp = spu_workload_fingerprint_cached(image, image_size);
    spu_dump_job_image(spu_job_dump_directory(), fp, image, image_size);
    spu_lifted_entry_fn fn = NULL;
    int image_id = 0;
    const spu_workload_entry* e = spu_workload_find_exact(fp);
    if (e) { fn = e->fn; image_id = e->image_id; }
    if (!fn) {
        fprintf(stderr,
            "[spu_workload] dispatch MISS fp=0x%016llX size=%u "
            "(no lifted SPU binary registered for this image)\n",
            (unsigned long long)fp, image_size);
        spu_workload_report_miss("sync", fp, image_size, args_ea);
        return 0;
    }

    /* Load the SPU ELF into a fresh local store, then run the lifted entry with
     * the task arg in r3. 256 KB is heap-allocated (too large for the stack,
     * and spu_run_lifted_job already builds a full spu_context on its stack). */
    /* This synchronous dispatcher is the sole owner of the fresh image.
     * Stage into the actual context, not an external/borrowed LS pointer.
     * Persistent task stores and published workers keep their old paths. */
    const char* direct = ps3_env_once("SPU_LS_DIRECT_STAGE");
    spu_context* owned = direct && !strcmp(direct, "1")
        ? (spu_context*)calloc(1, sizeof(*owned)) : NULL;
    uint8_t* ls = owned ? owned->ls_store : (uint8_t*)calloc(1, SPU_LS_SIZE);
    if (!ls) return 0;

    uint32_t entry = 0;
    if (!spu_elf_load_to_ls(image, image_size, ls, &entry)) {
        fprintf(stderr, "[spu_workload] dispatch fp=0x%016llX: not a valid SPU ELF\n", (unsigned long long)fp);
        free(owned ? (void*)owned : (void*)ls);
        return 0;
    }

    fprintf(stderr,
        "[spu_workload] dispatch HIT fp=0x%016llX entry=0x%05X args=0x%08X image=%d -> running\n",
        (unsigned long long)fp, entry, args_ea, image_id);

    if (owned)
        spu_run_lifted_job_abi_context(owned, ls, args_ea, image_id, 0, 0, 0);
    else
        spu_run_lifted_job_img(fn, ls, args_ea, image_id);

    free(owned ? (void*)owned : (void*)ls);
    return 1;
}

/* A dispatch MISS drops the program: the task, workload or job never runs,
 * and whatever waits on it (a taskset barrier, an atomic another task spins
 * on) waits forever with nothing pointing back here. Say so once per
 * program as an error naming what was dropped; SPU_MISS_FATAL=1 stops the
 * process instead, for runs that must not continue past unsupported work. */
static void spu_workload_report_miss(const char* path, uint64_t fp, uint32_t size,
                                     uint32_t owner_ea)
{
    static uint64_t seen[64];
    static unsigned nseen;
    static volatile LONG lock;
    static SRWLOCK parked_lock=SRWLOCK_INIT;
    const int blocking=spu_host_blocking_locks();
    int first = 1;
    if(blocking)AcquireSRWLockExclusive(&parked_lock);
    else while (InterlockedExchange(&lock, 1)) Sleep(0);
    for (unsigned k = 0; k < nseen; k++) if (seen[k] == fp) { first = 0; break; }
    if (first && nseen < 64) seen[nseen++] = fp;
    if(blocking)ReleaseSRWLockExclusive(&parked_lock);
    else InterlockedExchange(&lock, 0);
    const char* fatal = ps3_env_once("SPU_MISS_FATAL");
    const int abort_on_miss = fatal && *fatal == '1';
    if (!first && !abort_on_miss) return;
    fprintf(stderr,
        "[spu_workload] ERROR: %s dispatch of an SPU program with no lifted image "
        "(fp=0x%016llX size=%u owner=0x%08X) -- the program is DROPPED and will "
        "never run; anything waiting on it stalls. Lift and register this image "
        "(build_spu_workloads --input). Reported once per program; SPU_MISS_FATAL=1 aborts.\n",
        path, (unsigned long long)fp, size, owner_ea);
    fflush(stderr);
    if (abort_on_miss) abort();
}

/* Async dispatch: run the SPU job on its OWN host thread so the PPU caller is
 * not blocked. SPURS service/worker tasks are persistent — they loop waiting on
 * PPU-side signals (DMA, event flags, event queues), so running them inline (as
 * spu_workload_dispatch does) deadlocks: the PPU can never deliver the signal
 * the SPU is waiting for because it is stuck inside the dispatch. Real SPUs run
 * concurrently with the PPU; a detached host thread models that. The image bytes
 * and args live in the shared guest arena (vm_base), so they stay valid. */
typedef struct {
    const uint8_t*      image;
    uint32_t            image_size;
    uint32_t            args_ea;
    spu_lifted_entry_fn fn;
    int                 image_id;
    uint32_t            r3[4];        /* captured race-free at dispatch time */
    int                 have_r3;
    uint32_t            taskset_ea;   /* captured race-free at dispatch (globals get clobbered) */
    uint32_t            taskid;
    spu_task_pool_item  pool_item;    /* PS3RECOMP_SPU_TASK_POOL hand-off */
} spu_async_job;

/* ---- Persistent per-taskset local store (LBP_PERSIST_LS) ------------------
 * Real SPURS time-multiplexes a taskset's tasks onto SPUs, saving/restoring a
 * shared taskset context in LS. Our default model runs each task ONCE on a
 * fresh calloc'd LS, so state one task establishes (e.g. FMOD's SPU DSP handler
 * table at LS 0x39Dxx, built by the init task) is invisible to the next task of
 * the same taskset, which reads the uninitialised image sentinel and
 * branch-to-0's. Give each taskset a PERSISTENT LS reused across its task
 * dispatches (image loaded once, state retained) and SERIALIZE its tasks (one
 * at a time) so they observe each other's setup without racing the shared
 * store -- a cooperative approximation of the kernel's context save/restore.
 * With LBP_WS_DRAIN (a task parked in WAIT_SIGNAL resumes + releases the
 * taskset, letting the next task run), the FMOD init + DSP tasks share one LS
 * and the handler table is populated when the DSP dispatch reads it. Opt-in;
 * default keeps per-dispatch fresh LS. */
typedef struct {
    uint32_t taskset_ea;   /* 0 = free slot */
    uint32_t taskid;       /* slot key is (taskset, task): on real SPURS each
                            * task has a PRIVATE LS context (the kernel saves/
                            * restores per task); one shared slot per TASKSET
                            * serialized siblings behind one lock, and FMOD's
                            * persistent mixer (task 0, never returns) starved
                            * its producer (task 1) forever -- the mixer then
                            * DMA-polled a NULL control EA for the whole run. */
    uint8_t* ls;           /* persistent LS (NULL until first task loads it) */
    int      loaded;       /* image loaded into ls */
#ifdef _WIN32
    SRWLOCK  lock;         /* serializes re-dispatches of this ONE task */
#else
    pthread_mutex_t lock;
#endif
} spu_ts_ls_slot;

#define SPU_TS_LS_MAX 24
static spu_ts_ls_slot s_ts_ls[SPU_TS_LS_MAX];
#ifdef _WIN32
static SRWLOCK s_ts_ls_dir = SRWLOCK_INIT;
#else
static pthread_mutex_t s_ts_ls_dir = PTHREAD_MUTEX_INITIALIZER;
#endif

static int spu_persist_ls_enabled(void)
{ static int _p = -1; if (_p < 0) _p = ps3_env_once("LBP_PERSIST_LS") ? 1 : 0; return _p; }

/* ---- Global SPU execution serialization (LBP_SPU_SERIAL) ------------------
 * Default runs each SPU task on its own detached host thread, so N tasks race:
 * timing jitter sends each boot down a different path to a different dead end
 * (one run hangs on the FMOD DSP null, the next on an unrelated PPU init spin),
 * which makes any single failure impossible to reproduce and debug. Serialize:
 * only ONE SPU task executes at a time (global lock), so the SPU stage becomes
 * a fixed, repeatable sequence. A task that parks in WAIT_SIGNAL RELEASES the
 * lock so another task can run (and possibly signal it) -- cooperative, mirrors
 * a single SPU's task scheduling; with LBP_WS_DRAIN a genuinely unsignalled
 * task drains and releases. Opt-in; default keeps concurrent per-thread SPU. */
static int spu_serial_enabled(void)
{ static int _s = -1; if (_s < 0) _s = ps3_env_once("LBP_SPU_SERIAL") ? 1 : 0; return _s; }
#ifdef _WIN32
static SRWLOCK s_spu_serial = SRWLOCK_INIT;
void spu_serial_acquire(void){ if (spu_serial_enabled()) AcquireSRWLockExclusive(&s_spu_serial); }
void spu_serial_release(void){ if (spu_serial_enabled()) ReleaseSRWLockExclusive(&s_spu_serial); }
#else
static pthread_mutex_t s_spu_serial = PTHREAD_MUTEX_INITIALIZER;
void spu_serial_acquire(void){ if (spu_serial_enabled()) pthread_mutex_lock(&s_spu_serial); }
void spu_serial_release(void){ if (spu_serial_enabled()) pthread_mutex_unlock(&s_spu_serial); }
#endif

/* Find-or-create the slot for a (taskset, task) pair (directory lock held
 * briefly). Per-task keying is load-bearing: see spu_ts_ls_slot.taskid. */
static spu_ts_ls_slot* ts_ls_get(uint32_t taskset_ea, uint32_t taskid)
{
    spu_ts_ls_slot* slot = NULL;
#ifdef _WIN32
    AcquireSRWLockExclusive(&s_ts_ls_dir);
#else
    pthread_mutex_lock(&s_ts_ls_dir);
#endif
    for (int i = 0; i < SPU_TS_LS_MAX && !slot; i++)
        if (s_ts_ls[i].taskset_ea == taskset_ea && s_ts_ls[i].taskid == taskid)
            slot = &s_ts_ls[i];
    for (int i = 0; i < SPU_TS_LS_MAX && !slot; i++)
        if (s_ts_ls[i].taskset_ea == 0) {
            s_ts_ls[i].taskset_ea = taskset_ea;
            s_ts_ls[i].taskid = taskid;
#ifdef _WIN32
            InitializeSRWLock(&s_ts_ls[i].lock);
#else
            pthread_mutex_init(&s_ts_ls[i].lock, NULL);
#endif
            slot = &s_ts_ls[i];
        }
#ifdef _WIN32
    ReleaseSRWLockExclusive(&s_ts_ls_dir);
#else
    pthread_mutex_unlock(&s_ts_ls_dir);
#endif
    return slot;
}

/* Minimal taskset scheduling for tasks the PPU never created.
 *
 * SPU code can create tasks itself, or mark existing ones ready, and rely on
 * the taskset policy module to schedule them. Tasks created from the PPU are
 * dispatched by our cellSpursCreateTask, but nothing looked at the taskset
 * afterwards, so SPU-scheduled work never ran. Guitar Hero III's Havok task
 * hands the rest of each physics step to other tasks and EXITs, and the step
 * then waits forever.
 *
 * Runs when a task of the taskset returns (our runner returns on the EXIT
 * syscall; waiting tasks park instead). The returning task's ready, pending
 * and enabled bits are cleared, as the real policy does on exit, and every
 * other enabled task that is pending or ready and not already running here is
 * started from its ELF.
 *
 * Taskset layout: bitsets of 16 bytes at +0x10 ready, +0x20 pending,
 * +0x30 enabled (task 0 = MSB of byte 0); task_info[t] at +0x80 + 0x30*t with
 * the ELF EA at +0x14 and the context save EA at +0x1C. */
/* Process-lifetime hash directory; publish immutable links once. Mutable
 * state and legacy join records are protected by ts_lock. */
#define TS_BUCKETS 256u
enum task_dispatch_state { TS_IDLE, TS_STARTING, TS_SUBMITTED, TS_RUNNING, TS_UNAVAILABLE, TS_FAILED };
typedef struct ts_record {
    uint32_t ea;
    struct ts_record* next;
    uint8_t state[128], legacy[128];
    uint32_t exit_code[128];
    int registered, v2;
} ts_record;
static ts_record* s_ts_run[TS_BUCKETS];
static volatile LONG s_ts_lock;
static SRWLOCK s_ts_parked_lock=SRWLOCK_INIT;
static _Thread_local int s_ts_held;
static void ts_lock(void) {
    if(spu_host_blocking_locks())AcquireSRWLockExclusive(&s_ts_parked_lock);
    else while(InterlockedExchange(&s_ts_lock,1)) Sleep(0);
}
static void ts_unlock(void) {
    if(spu_host_blocking_locks())ReleaseSRWLockExclusive(&s_ts_parked_lock);
    else InterlockedExchange(&s_ts_lock,0);
}
static unsigned ts_bucket(uint32_t ea) { return ((ea>>7)*2654435761u)>>24; }
static ts_record* ts_find(uint32_t ea)
{
    for(ts_record* p=__atomic_load_n(&s_ts_run[ts_bucket(ea)],__ATOMIC_ACQUIRE);p;p=p->next)
        if(p->ea==ea)return p;
    return NULL;
}
static ts_record* ts_get(uint32_t ea)
{
    ts_record* p=ts_find(ea);
    if(p)return p;
    p=(ts_record*)calloc(1,sizeof(*p));if(!p)return NULL;
    unsigned i=ts_bucket(ea);p->ea=ea;p->next=s_ts_run[i];
    __atomic_store_n(&s_ts_run[i],p,__ATOMIC_RELEASE);return p;
}
static uint8_t* ts_states(uint32_t ea)
{
    ts_record* p=ts_get(ea);return p?p->state:NULL;
}
static int spu_taskset_state(uint32_t ea,uint32_t t,enum task_dispatch_state state)
{
    if(!ea)return 1;
    if(t>=128)return 0;
    if(!s_ts_held)ts_lock();
    uint8_t* states=ts_states(ea);
    if(states)states[t]=(uint8_t)state;
    if(!s_ts_held)ts_unlock();
    return states!=NULL;
}
void spu_taskset_mark_running(uint32_t ea,uint32_t t)
{
    (void)spu_taskset_state(ea,t,TS_STARTING);
}
int spu_taskset_reserve_creation(uint32_t ea,uint32_t max_tasks,uint32_t* out)
{
    extern uint8_t* vm_base;
    extern void spu_lockline_lock(void),spu_lockline_unlock(void),spu_coh_notify_write(uint32_t);
    if(!ea||!out)return -1;
    if(max_tasks>128)max_tasks=128;
    ts_lock();ts_record* p=ts_get(ea);
    if(!p){ts_unlock();return -1;}
    spu_lockline_lock();
    uint32_t t;
    for(t=0;t<max_tasks;++t){
        uint8_t m=(uint8_t)(0x80u>>(t&7));
        if((vm_base[ea+0x30+t/8]&m)||p->state[t]==TS_STARTING||
           p->state[t]==TS_SUBMITTED||p->state[t]==TS_RUNNING)continue;
        for(unsigned off=0;off<=0x50;off+=0x10)vm_base[ea+off+t/8]&=(uint8_t)~m;
        p->state[t]=TS_STARTING;p->legacy[t]=1;p->exit_code[t]=0;
        vm_base[ea+0x30+t/8]|=m;spu_coh_notify_write(ea);break;
    }
    spu_lockline_unlock();ts_unlock();*out=t;return t<max_tasks?1:0;
}
static int ts_claim_dispatch(uint32_t ea,uint32_t t)
{
    if(!ea)return 1;
    if(t>=128)return -1;
    if(!s_ts_held)ts_lock();
    uint8_t* states=ts_states(ea);int rc=-1;
    if(states){
        rc=(states[t]==TS_SUBMITTED||states[t]==TS_RUNNING)?0:1;
        if(rc)states[t]=TS_SUBMITTED;
    }
    if(!s_ts_held)ts_unlock();
    return rc;
}
void spu_taskset_abort_creation(uint32_t ea,uint32_t t)
{
    if(!ea||t>=128)return;
    extern uint8_t* vm_base;
    extern void spu_lockline_lock(void),spu_lockline_unlock(void),spu_coh_notify_write(uint32_t);
    ts_lock();ts_record* p=ts_find(ea);
    if(p&&(p->state[t]==TS_STARTING||p->state[t]==TS_SUBMITTED)){
        spu_lockline_lock();
        uint8_t m=(uint8_t)(0x80u>>(t&7));
        for(unsigned off=0;off<=0x50;off+=0x10)vm_base[ea+off+t/8]&=(uint8_t)~m;
        p->state[t]=TS_IDLE;p->legacy[t]=0;p->exit_code[t]=0;
        spu_coh_notify_write(ea);spu_lockline_unlock();
    }
    ts_unlock();
}
int spu_taskset_legacy_join(uint32_t ea,uint32_t t,uint32_t* code)
{
    if(t>=128)return 0;
    ts_lock();ts_record* p=ts_find(ea);int ok=p&&p->legacy[t];
    if(ok){*code=p->exit_code[t];p->legacy[t]=0;}
    ts_unlock();return ok;
}

/* CellSpursTaskset2 keeps a 16-byte task_exit_code[128] at +0x1980 that the
     * SPU-side join reads: byte 14 must be 0 (non-zero reads as ESRCH), byte 15 low nibble =
     * state (2 = exited, 4 = joined), exit code at +8. The SPURS kernel writes
     * it when a task exits; nothing here did, so a task that joins its workers
     * (Havok's master SPU task does) retried forever and the PPU waited on it.
     * Only Taskset2s have the array -- a v1 taskset ends at 0x1900. */
void spu_taskset2_register(uint32_t ea)
{
    ts_lock();ts_record* p=ts_get(ea);
    if(p)__atomic_store_n(&p->v2,1,__ATOMIC_RELEASE);
    ts_unlock();
}
static int spu_taskset_is_v2(uint32_t ea)
{
    ts_record* p=ts_find(ea);return p&&__atomic_load_n(&p->v2,__ATOMIC_ACQUIRE);
}
void spu_taskset2_set_exit(uint32_t taskset_ea, uint32_t task, int exited, uint32_t code)
{
    extern uint8_t* vm_base;
    if (task >= 128 || !spu_taskset_is_v2(taskset_ea)) return;
    extern void spu_lockline_lock(void); extern void spu_lockline_unlock(void);
    extern void spu_coh_notify_write(uint32_t);
    const uint32_t ea = taskset_ea + 0x1980 + 16u * task;
    uint8_t* e = vm_base + ea;
    spu_lockline_lock();   /* a joining SPU may hold a reservation on this line */
    memset(e, 0, 16);
    if (exited) {
        e[8] = (uint8_t)(code >> 24); e[9] = (uint8_t)(code >> 16); e[10] = (uint8_t)(code >> 8); e[11] = (uint8_t)code;
        e[15] = 2;   /* exited, not yet joined; byte 14 must stay 0 or the join reports ESRCH */
    }
    spu_coh_notify_write(ea);
    spu_lockline_unlock();
}

static void ts_retire_locked(uint32_t ea,uint32_t task,uint32_t code)
{
    extern uint8_t* vm_base;
    extern void spu_lockline_lock(void),spu_lockline_unlock(void),spu_coh_notify_write(uint32_t);
    extern void spu_taskset_round_drop(uint32_t,uint32_t);
    if(task>=128)return;
    ts_record* p=ts_find(ea);
    spu_taskset2_set_exit(ea,task,1,code);
    spu_taskset_round_drop(ea,task);
    spu_lockline_lock();
    const uint8_t m=(uint8_t)(0x80u>>(task&7));
    for(unsigned off=0;off<=0x50;off+=0x10)vm_base[ea+off+task/8]&=(uint8_t)~m;
    if(p){p->state[task]=TS_IDLE;p->exit_code[task]=code;}
    spu_coh_notify_write(ea);spu_lockline_unlock();
}
static void spu_taskset_task_exited(uint32_t taskset_ea, uint32_t done_task, uint32_t exit_code)
{
    extern uint8_t* vm_base;
    extern uint32_t g_ydkj_real_taskset_ea, g_ydkj_real_taskid;
    extern void spu_lockline_lock(void); extern void spu_lockline_unlock(void);
    extern void spu_coh_notify_write(uint32_t);
    ts_lock(); s_ts_held = 1;
    uint8_t* ts = vm_base + taskset_ea;
    uint8_t* states = ts_states(taskset_ea);
    if(done_task<128)ts_retire_locked(taskset_ea,done_task,exit_code);
    /* The ready/pending/enabled bitsets share the taskset's first line with the
     * SPU task library (GETLLAR/PUTLLC) and with cellSpursCreateTask, which
     * update them under the lock-line lock. Update them under the same lock,
     * then drop the reservations on the line, so neither side undoes the
     * other's change. Tasks to start are collected here and dispatched after
     * the lock is released (the dispatch writes guest memory itself). */
    uint32_t start_t[128], start_elf[128], start_ctx[128];
    size_t start_sz[128];
    int n_start = 0;
    spu_lockline_lock();
    for (uint32_t t = 0; t < 128 && states; t++) {
        uint8_t m = (uint8_t)(0x80u >> (t & 7));
        if (!(ts[0x30 + t / 8] & m) || (states[t]!=TS_IDLE && states[t]!=TS_FAILED)) continue;
        if (!((ts[0x10 + t / 8] | ts[0x20 + t / 8]) & m)) continue;
        const uint8_t* ti = ts + 0x80 + 0x30 * t;
        uint32_t elf = ((uint32_t)ti[0x14] << 24) | ((uint32_t)ti[0x15] << 16) |
                       ((uint32_t)ti[0x16] << 8) | ti[0x17];
        elf &= ~0xFu;   /* low bits are flags: an SPU-side CreateTask2 stores elf|4 */
        uint32_t ctx = ((uint32_t)ti[0x1C] << 24) | ((uint32_t)ti[0x1D] << 16) |
                       ((uint32_t)ti[0x1E] << 8) | ti[0x1F];
        /* TaskInfo stores ELF metadata in the low three bits. Keep those
         * guest bytes intact and use only the address for loading. */
        elf &= ~7u;
        if (!elf) continue;
        size_t sz = spu_elf_image_size(vm_base + elf, 2u * 1024 * 1024);
        if (!sz) continue;
        ts[0x20 + t / 8] &= (uint8_t)~m;
        states[t]=TS_STARTING;
        start_t[n_start] = t; start_elf[n_start] = elf; start_ctx[n_start] = ctx;
        start_sz[n_start] = sz; n_start++;
    }
    spu_coh_notify_write(taskset_ea);
    spu_lockline_unlock();
    for (int i = 0; i < n_start; i++) {
        fprintf(stderr, "[taskset] start task %u of taskset 0x%08X elf=0x%08X "
                        "(after task %u exited)\n", start_t[i], taskset_ea, start_elf[i], done_task);
        g_ydkj_real_taskset_ea = taskset_ea; g_ydkj_real_taskid = start_t[i];
        int rc=spu_workload_dispatch_task_async_ex(vm_base + start_elf[i], (uint32_t)start_sz[i],
                                                   start_ctx[i], taskset_ea, start_t[i]);
        if(rc==SPU_TASK_DISPATCH_HOST_ERROR){
            // No future scan is guaranteed. Publish terminal failure for
            // the already-accepted guest task instead of leaving it pending.
            ts_retire_locked(taskset_ea,start_t[i],0x80010004u);
            fprintf(stderr,"[spu_workload] task %u launch failed; retired with ENOMEM\n",start_t[i]);
        }
    }
    s_ts_held = 0; ts_unlock();
}

/* Start any task that is enabled + ready/pending but not running. The scan
 * otherwise runs only when a task exits, and a task an SPU creates after the
 * last exit (Havok's master recreates its workers) was never noticed. */
void spu_taskset_start_pending(uint32_t taskset_ea)
{
    if (taskset_ea) spu_taskset_task_exited(taskset_ea, 0xFFFFFFFFu, 0);
}

static void spu_async_run(spu_async_job* j)
{
    spu_taskset_state(j->taskset_ea, j->taskid, TS_RUNNING);
    uint32_t init_error=0;
    /* Persistent per-taskset LS: acquire (+serialize) the taskset's LS, or fall
     * back to a fresh per-dispatch LS when disabled / no taskset. */
    spu_ts_ls_slot* ts_slot = NULL;
    int did_load = 0;           /* whether THIS dispatch (re)loaded the image */
    if (spu_persist_ls_enabled() && j->taskset_ea && j->image_id != 22)
        ts_slot = ts_ls_get(j->taskset_ea, j->taskid);
    uint8_t* ls;
    if (ts_slot) {
#ifdef _WIN32
        AcquireSRWLockExclusive(&ts_slot->lock);   /* serialize this taskset */
#else
        pthread_mutex_lock(&ts_slot->lock);
#endif
        if (!ts_slot->ls) ts_slot->ls = (uint8_t*)calloc(1, SPU_LS_SIZE);
        ls = ts_slot->ls;
        { static int _n = 0; if (PS3_LOG_FIRST(_n, 24))
            fprintf(stderr, "[persist-ls] taskset=0x%08X task=%u image=%d %s\n",
                    j->taskset_ea, j->taskid, j->image_id,
                    ts_slot->loaded ? "REUSE (state retained)" : "first load"); fflush(stderr); }
    } else {
        ls = (uint8_t*)calloc(1, SPU_LS_SIZE);
    }
    if (!ls) init_error=0x80010004u; /* CELL_ENOMEM */
    if (ls) {
        uint32_t entry = 0;
        /* Load the image only on a taskset's FIRST task (or every dispatch when
         * not persisting) -- reusing preserves the prior task's LS state. */
        int loaded = (ts_slot && ts_slot->loaded)
                   ? 1
                   : (did_load = 1, spu_elf_load_to_ls(j->image, j->image_size, ls, &entry));
        if (ts_slot && did_load && loaded) ts_slot->loaded = 1;
        if (!loaded) {
            init_error=0x80010002u; /* CELL_EINVAL */
            fprintf(stderr, "[spu_workload] async image=%d ELF LOAD FAILED\n", j->image_id);
        }
        if (loaded) {
            /* YDKJ_CRI_POLICY (cri build experiment): the cri SPU task
             * (image 22) calls the SPURS task-API via a jump table at LS 0x2700
             * and reads its task descriptor at LS 0x2FB0 — both POLICY-provided,
             * not in the task ELF (so it branch-to-0's at func_00026DE0). Preload
             * the policy module (libsre @0x30021480 -> LS 0xA00) and write the
             * task descriptor {0xFFFFFFFF, 0x400, 0x2700, 0x3000} at 0x2FB0, then
             * run the cri task, to see how much further it gets. Diagnostic only. */
            if (j->image_id == 22 && ps3_env_once("YDKJ_CRI_TASKSET")) {
                /* cri build: load the TASKSET POLICY module (libsre 0x23680 ->
                 * LS 0xA00) alongside the cri task (already at 0x3000), then RUN
                 * THE POLICY ENTRY (tsp_spu_func_00000A00) under image 23. The
                 * policy builds the 0x2700 task-API table + dispatches the cri
                 * task. Needs the SpursKernelContext at LS[0x1C0] (instance ptr)
                 * + r80=0x100 context base, mirroring the kernel->policy handoff. */
                extern uint8_t* vm_base;
                extern void tsp_spu_func_00000A00(spu_context*);
                if (vm_base) memcpy(ls + 0xA00, vm_base + 0x30023680, 0x2200);
                /* Build the REAL SpursTasksetContext at LS 0x2700 (taskset ptr @0x27B8,
                 * TaskInfo @0x2780, syscallAddr @0x27C4) from the actual game taskset,
                 * so the policy's DMAs read valid data instead of garbage. The instance
                 * ptr (LS[0x1C0]) was a hardcoded 0x40009D00 that mismatched the game's
                 * real 0x40009F00 -> policy DMA'd garbage -> null branches. */
                extern uint64_t spurs_pm_build_context(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t);
                extern uint32_t g_ydkj_real_spurs_ea;
                if (j->taskset_ea)
                    spurs_pm_build_context(ls, j->taskset_ea, j->taskid, 0, 0);
                uint32_t inst = g_ydkj_real_spurs_ea ? g_ydkj_real_spurs_ea : 0x40009D00u;
                uint8_t* p = ls + 0x1C0;
                p[0]=0; p[1]=0; p[2]=0; p[3]=0;                 /* hi32 of u64 */
                p[4]=(uint8_t)(inst>>24); p[5]=(uint8_t)(inst>>16);
                p[6]=(uint8_t)(inst>>8);  p[7]=(uint8_t)inst;   /* lo32 */
                fprintf(stderr, "[cri] YDKJ_CRI_TASKSET: loaded taskset policy@0xA00, LS[0x1C0]=inst, running policy entry (img23)\n");
                fflush(stderr);
                /* Run the taskset policy entry instead of the cri task entry.
                 * (Declared by spu_lifted_job.h -- a local extern re-declaration
                 * here conflicts with the header's static inline under clang.) */
                int32_t prc = spu_run_lifted_job_abi(tsp_spu_func_00000A00, ls,
                                                     j->args_ea, 23, 1, j->have_r3 ? j->r3 : 0, 0);
                fprintf(stderr, "[cri] taskset policy RETURNED rc=%d\n", prc);
                fflush(stderr);
                free(ls);
                if(j->taskset_ea)spu_taskset_task_exited(j->taskset_ea,j->taskid,(uint32_t)prc);
                free(j); return;
            }
            /* YDKJ HLE cri-task path (image 22, cri_mpvps3spurs.elf): the real
             * SPURS kernel/policy would build the task's SpursTasksetContext (LS
             * 0x2700) before dispatch. In the HLE-cellSpurs path we dispatch the
             * task ELF directly, so LS 0x2700 is empty and the task branch-to-0's:
             * cri func_00026DE0 reads syscallAddr@0x27C4 (=0) and branches there.
             * Plant a minimal context so the task-API call lands on the HLE syscall
             * trampoline (LS 0xA70, intercepted in spu_channels.c) + the task
             * descriptor @0x2FB0. Adopted from JonathanDC64/ps3recomp (aaea4158).
             * Gate: default on for image 22 unless YDKJ_NO_CRI_CTX. */
            if (j->image_id == 22 && !ps3_env_once("YDKJ_NO_CRI_CTX")) {
                extern uint64_t spurs_pm_build_context(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t);
                #define LSBE32(o,v) do{uint32_t _v=(v);ls[(o)+0]=(uint8_t)(_v>>24);ls[(o)+1]=(uint8_t)(_v>>16);ls[(o)+2]=(uint8_t)(_v>>8);ls[(o)+3]=(uint8_t)_v;}while(0)
                if (j->taskset_ea && !ps3_env_once("YDKJ_MINIMAL_CTX")) {
                    /* REAL taskset context: build the SpursTasksetContext at LS 0x2700
                     * from the actual BE CellSpursTaskset (spurs ptr, args, TaskInfo)
                     * so the cri leaf reads valid data instead of my planted guesses. */
                    uint64_t elf = spurs_pm_build_context(ls, j->taskset_ea, j->taskid, 0, 0);
                    /* --- Golden-reference context fields for the CRI task, recovered from a
                     * WORKING RPCS3 SPU-LS snapshot via caner's rpcs3-guest-memory-dumper fork
                     * (github.com/canersaka/rpcs3-guest-memory-dumper): YDKJ BLUS30569, SPU0
                     * "CellSpursKernel0" mid-cri-decode. These are what the cri task's context
                     * validator (func_00026E80/F18/FC4) reads; our values differed and tripped
                     * its 0x80410911 error path. CRI-SCOPED (image 22 only) -- overriding these
                     * in the shared build_context breaks the audio SPURS task. */
                    LSBE32(0x2840, 0x53505552u); LSBE32(0x2844, 0x53544153u); /* moduleId "SPURSTASK MODULE" */
                    LSBE32(0x2848, 0x4B204D4Fu); LSBE32(0x284C, 0x44554C45u);
                    /* TI_LS_PATTERN = full-coverage (all-ones). The prior "golden fix"
                     * set this to 0 from the decode-time RPCS3 LS dump, but that region
                     * is post-validation (also zero) so it wasn't authoritative. Runtime
                     * probe YDKJ_CRI_GATE1TRACE proved 0 makes the validator func_00026E80
                     * return 0x8041090F (busy-spin poll); all-ones makes it return 0 -- the
                     * task then passes and reaches the taskset-state getllar (func_00027028).
                     * Verified by direct r3 read (YDKJ_G1_LSPAT=0xFFFFFFFF -> r3=0). */
                    LSBE32(0x27A0, 0xFFFFFFFFu); LSBE32(0x27A4, 0xFFFFFFFFu);
                    LSBE32(0x27A8, 0xFFFFFFFFu); LSBE32(0x27AC, 0xFFFFFFFFu);
                    LSBE32(0x27D0, 0x1F);                       /* dmaTagId = 0x1F (build_context wrote 0) */
                    /* still plant the cri-specific task descriptor @0x2FB0 that build_context
                     * doesn't cover (cri func_00026DE0 reads it). */
                    LSBE32(0x2FB0, 0xFFFFFFFFu); LSBE32(0x2FB4, 0x400);
                    LSBE32(0x2FB8, 0x2700);      LSBE32(0x2FBC, 0x3000);
                    /* GATE1 SWEEP (YDKJ_G1_*): the validator func_00026E80 reads the
                     * TI_CONTEXT(0x2798)/TI_LS_PATTERN(0x27A0) region; YDKJ_CRI_GATE1TRACE
                     * proved r16=rotqby(LS[0x2798],8)=0 forces its 0x8041090F return. The
                     * decode-time RPCS3 dump has this region zero (post-validation), so it
                     * can't be diffed -- sweep candidate values here and read the probe's
                     * r3. Overrides the plants above so one build tests many values. */
                    { const char* _e;
                      if ((_e=ps3_env_once("YDKJ_G1_LSPAT"))) { uint32_t v=(uint32_t)strtoul(_e,0,0);
                          LSBE32(0x27A0,v); LSBE32(0x27A4,v); LSBE32(0x27A8,v); LSBE32(0x27AC,v); }
                      if ((_e=ps3_env_once("YDKJ_G1_CTX")))   { uint32_t v=(uint32_t)strtoul(_e,0,0);
                          LSBE32(0x2798,v); LSBE32(0x279C,v); } }
                    fprintf(stderr, "[cri] REAL SpursTasksetContext built from taskset 0x%08X task %u (elf=0x%llX)\n",
                            j->taskset_ea, j->taskid, (unsigned long long)elf);
                } else {
                    LSBE32(0x27C0, 0x100);     /* kernelMgmtAddr -> SPURS kernel ctx @LS 0x100 */
                    LSBE32(0x27C4, 0xA70);     /* syscallAddr -> HLE PM syscall trampoline (0xA70) */
                    LSBE32(0x2FB0, 0xFFFFFFFFu); LSBE32(0x2FB4, 0x400);
                    LSBE32(0x2FB8, 0x2700);      LSBE32(0x2FBC, 0x3000);
                    fprintf(stderr, "[cri] HLE cri-task ctx (minimal plant): syscallAddr@0x27C4=0xA70\n");
                }
                #undef LSBE32
                fflush(stderr);
            }
            /* Dump the 64-byte decode context the cri task will DMA from eaContext
             * (r3.word1 = args_ea). This is the job the game's cri_mpv PPU layer is
             * supposed to populate (video-data EA, output buffer). If it's zero/garbage
             * the PPU layer never wrote a real job -> the task decodes nothing. */
            if (j->image_id == 22 && j->args_ea) {
                extern uint8_t* vm_base;
                const uint8_t* c = vm_base + (j->args_ea & 0x0FFFFFFFu);
                fprintf(stderr, "[cri] eaContext=0x%08X 64B decode-context:", j->args_ea);
                for (int i = 0; i < 64; i++) { if ((i&15)==0) fprintf(stderr,"\n     +%02X:", i); fprintf(stderr, " %02X", c[i]); }
                fprintf(stderr, "\n"); fflush(stderr);
            }
            /* Async dispatch is the SPURS-task path: the entry expects the SPURS
             * task kernel ABI in r3 ({0x40 marker, eaContext, queue EA, ...}),
             * captured at dispatch time (j->r3) so it doesn't race the PPU
             * overwriting the stack-allocated context. */
            /* Generic SPURS taskset task (LBP's audio SPEEX/MultiStream tasks,
             * image 6/7 — anything but the cri image 22 handled above): the real
             * kernel runs the task UNDER the taskset policy, which plants a
             * SpursTasksetContext at LS 0x2700 (taskset header, TaskInfo, and
             * syscallAddr=0xA70) and enters it with r3 = task args, r4 = {spurs,
             * taskset args}. We dispatch the task ELF directly, so without this it
             * runs with r3=r4=0 and no context and SPINS FOREVER (observed: image
             * 6/7 ENTER + RUN, never RETURN, 0 DMA, PPU blocks on EventFlag 0x0100).
             * Build the context here from the real taskset CreateTask recorded;
             * spu_run_lifted_job_abi then sets r3/r4 off the 0xA70 sentinel.
             * Env-gated while bringing this up — default leaves every path as-is. */
            /* Timing probe: a real SPURS task is dispatched when work is signaled.
             * We dispatch immediately at CreateTask. If LBP fills the task's work
             * buffer slightly LATER, delaying the run lets it see real data (=>
             * timing bug, fix = defer/re-dispatch on signal); if it still loops on
             * a null base, the buffer is never filled (=> an audio HLE gap). */
            if (j->image_id != 22) {
                const char* d = ps3_env_once("LBP_TASK_DELAY");
                if (d && *d) {
#ifdef _WIN32
                    Sleep((unsigned)(atoi(d) * 1000));
#endif
                }
            }
            /* A generic SPURS taskset task (image != cri 22) MUST get its
             * SpursTasksetContext planted at LS 0x2700 -- the real kernel builds
             * it from the taskset before entry, and the task reads its args and
             * every DMA base pointer out of it. Without it the task runs with a
             * null base and DMAs EVERYTHING from EA 0 (observed on LBP's FMOD
             * mixer: 105k GETs from ea=0x0, degenerate handler targets ->
             * branch-to-0, and the PPU pump blocks forever on EventFlag 0x0100).
             * Planting it makes the mixer read the real FMOD control block
             * (0x0094F5xx) and the EventFlag handshake completes. Default ON;
             * LBP_NO_TASKSET restores the old direct-dispatch for comparison. */
            if (j->image_id != 22 && !ps3_env_once("LBP_NO_TASKSET")) {
                extern uint64_t spurs_pm_build_context(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t);
                /* Use the taskset+taskid captured for THIS job at dispatch (not the
                 * globals, which the next CreateTask clobbers -- the race that made
                 * both audio tasks run task 1's descriptor). */
                if (j->taskset_ea) {
                    spurs_pm_build_context(ls, j->taskset_ea, j->taskid, 0, 0);
                    fprintf(stderr, "[taskset] built SpursTasksetContext image=%d "
                            "taskset=0x%08X task=%u\n", j->image_id,
                            j->taskset_ea, j->taskid); fflush(stderr);
                }
            }
            /* ---- Bink-layer probe + real-policy A/B (image 3 = binkspu) ----
             * (1) dump binkspu's Bink work-descriptor at its arg EA so we can see
             *     the output-plane EAs and the plane+0x50 "needs-decode" gate that
             *     gates the frame-output PUT (all prior PUTs went to the 0x927E80
             *     control block, never a plane). This tells us whether the missing
             *     output EA is a Bink/PPU-layer field (this descriptor) or a SPURS
             *     taskset-context field (LS 0x2700, below).
             * (2) LBP_REAL_POLICY: run the REAL lifted taskset policy to build its
             *     SpursTasksetContext and diff it against the C reimpl build_context
             *     planted in `ls` -- shows exactly which fields differ. */
            if (j->image_id == 3) {
                extern uint8_t* vm_base;
                uint32_t arg = j->args_ea;
                /* SPU DMA maps EAs as vm_base + (uint32_t)ea with NO masking
                 * (spu_dma.h:186); vm_base spans the full 4GB so VRAM 0xC0000000+
                 * is directly addressable. (The earlier &0x0FFFFFFF mask read main
                 * code at 0x10B88 instead of the real VRAM descriptor.) */
                #define RDBE32(base, off) (((uint32_t)(base)[(off)]<<24)|((uint32_t)(base)[(off)+1]<<16)| \
                                           ((uint32_t)(base)[(off)+2]<<8)|(base)[(off)+3])
                if (vm_base && arg >= 0x10000) {
                    const uint8_t* d = vm_base + arg;         /* FULL EA, no mask */
                    fprintf(stderr, "[bink-desc] arg=0x%08X 256B work-descriptor:", arg);
                    uint32_t words[64];
                    for (int i = 0; i < 256; i += 16) {
                        fprintf(stderr, "\n   +%03X:", i);
                        for (int k = 0; k < 16; k += 4) {
                            uint32_t w = RDBE32(d, i+k); words[(i+k)/4] = w;
                            fprintf(stderr, " %08X", w);
                        }
                    }
                    fprintf(stderr, "\n");
                    /* Follow each plausible pointer one level: dump +0x00..+0x60 so
                     * the output-plane EA + the plane+0x50 "needs-decode" gate show. */
                    for (int wi = 0; wi < 64; wi++) {
                        uint32_t p = words[wi];
                        if (p < 0x10000 || (p >= 0x50000000u && p < 0xC0000000u)) continue;
                        const uint8_t* q = vm_base + p;
                        fprintf(stderr, "  [desc+%02X]=0x%08X -> +00:%08X +40:%08X +50:%08X(gate) +54:%08X\n",
                                wi*4, p, RDBE32(q,0), RDBE32(q,0x40), RDBE32(q,0x50), RDBE32(q,0x54));
                    }
                    fflush(stderr);
                }
                if (ps3_env_once("LBP_REAL_POLICY") && j->taskset_ea) {
                    extern int spurs_run_taskset_policy_probe(uint32_t,uint32_t,uint32_t,
                                                              uint64_t,uint32_t,uint8_t*,uint32_t);
                    /* spurs EA from the taskset header lo32 @ +0x64 (be64 @0x60). */
                    uint32_t ts = j->taskset_ea;
                    uint32_t spurs_ea = 0;
                    if (vm_base) { const uint8_t* t = vm_base + ts;
                        spurs_ea = RDBE32(t, 0x64);
                        /* Why did the policy exit without dispatching? Dump the task
                         * bitsets it reads (task N = bit 127-N; task 2 = bit 125). */
                        fprintf(stderr, "[taskset-bits] RUNNING=%08X%08X READY=%08X%08X ENABLED=%08X%08X SIGNALLED=%08X%08X WAITING=%08X%08X\n",
                                RDBE32(t,0x00),RDBE32(t,0x04), RDBE32(t,0x10),RDBE32(t,0x14),
                                RDBE32(t,0x30),RDBE32(t,0x34), RDBE32(t,0x40),RDBE32(t,0x44),
                                RDBE32(t,0x50),RDBE32(t,0x54)); }
                    uint8_t real2700[0x180];
                    int st = spurs_run_taskset_policy_probe(ts, j->taskid, spurs_ea,
                                                            (uint64_t)ts, 3, real2700, sizeof real2700);
                    fprintf(stderr, "[real-pm] status=0x%X -- LS 0x2700 diff (build_context vs real policy):\n", st);
                    for (uint32_t o = 0; o < sizeof real2700; o += 4) {
                        uint32_t bc = ((uint32_t)ls[0x2700+o]<<24)|((uint32_t)ls[0x2700+o+1]<<16)|
                                      ((uint32_t)ls[0x2700+o+2]<<8)|ls[0x2700+o+3];
                        uint32_t rp = ((uint32_t)real2700[o]<<24)|((uint32_t)real2700[o+1]<<16)|
                                      ((uint32_t)real2700[o+2]<<8)|real2700[o+3];
                        if (bc != rp)
                            fprintf(stderr, "   0x%04X: build=%08X real=%08X\n", 0x2700+o, bc, rp);
                    }
                    /* EMPIRICAL TEST (LBP_POLICY_CTX): overlay the REAL policy's
                     * SpursTasksetContext onto binkspu's LS 0x2700, replacing the C
                     * reimpl, then let binkspu run with it. If the movie plane fills
                     * (not green) the policy's fuller ctx is the fix (H1); if still
                     * green, the frame-output gate is Bink-layer (H2). Keeps the
                     * build_context 0x100 kernel ctx (moduleId "TK") intact. */
                    if (ps3_env_once("LBP_POLICY_CTX")) {
                        memcpy(ls + 0x2700, real2700, sizeof real2700);
                        fprintf(stderr, "[real-pm] OVERLAID policy ctx onto binkspu LS 0x2700 (LBP_POLICY_CTX)\n");
                    }
                    fflush(stderr);
                }
                #undef RDBE32
            }
            spu_serial_acquire();       /* one SPU task runs at a time (LBP_SPU_SERIAL) */
            int32_t rc = spu_run_lifted_job_abi(j->fn, ls, j->args_ea, j->image_id,
                                                1, j->have_r3 ? j->r3 : 0, 0);
            /* YDKJ_CRI_RESUME: a real SPURS task is PERSISTENT -- on yield (num=0)
             * the kernel re-enters it when work is signaled. Our HLE runs it once,
             * so it polls the (concurrently PPU-updated) eaContext, finds no work,
             * yields and exits before the PPU marks work-ready. Approximate the
             * resume by re-running the task (fresh context re-read from eaContext)
             * in a bounded loop until it actually DECODES (a >256B video GET sets
             * g_cri_video_dma) or we time out. This does NOT fake data: the task
             * only decodes if the PPU genuinely populated real work meanwhile. */
            if (j->image_id == 22 && ps3_env_once("YDKJ_CRI_RESUME") && !g_cri_video_dma) {
                for (int attempt = 0; attempt < 400 && !g_cri_video_dma; attempt++) {
#ifdef _WIN32
                    Sleep(3);
#else
                    /* The pause is the point: it is the window in which the
                     * PPU marks work ready. Without it the 400 attempts are
                     * spent before the producer runs at all. */
                    { struct timespec _d = { 0, 3 * 1000 * 1000 }; nanosleep(&_d, NULL); }
#endif
                    memset(ls, 0, SPU_LS_SIZE);
                    uint32_t e2 = 0;
                    if (!spu_elf_load_to_ls(j->image, j->image_size, ls, &e2)) break;
                    rc = spu_run_lifted_job_abi(j->fn, ls, j->args_ea, j->image_id,
                                                1, j->have_r3 ? j->r3 : 0, 0);
                    if (g_cri_video_dma) {
                        fprintf(stderr, "[cri] RESUME: cri task DECODED real video (attempt %d)\n", attempt);
                        break;
                    }
                }
                if (!g_cri_video_dma)
                    fprintf(stderr, "[cri] RESUME: no work-ready after 400 polls (PPU never marked work)\n");
                fflush(stderr);
            }
            /* YDKJ_CRI_WAKE probe: on cri task (image 22) completion, wake any PPU
             * completion-waiter (the SPU->PPU cellSpursEventFlag completion isn't
             * propagated yet). Tests whether the game then advances to draw content. */
            if (j->image_id == 22 && ps3_env_once("YDKJ_CRI_WAKE")) {
                extern void ydkj_wake_all_event_flags(void);
                ydkj_wake_all_event_flags();
                fprintf(stderr, "[cri] YDKJ_CRI_WAKE: woke all event-flag waiters on cri completion\n");
            }
            /* SPU_LS_DUMP=<prefix>: write this job's whole local store when it
             * ends. A reference dump from real hardware is a full local store,
             * so the only way to ask "what ELSE is different" -- rather than
             * checking one guessed word at a time -- is to diff all 256 KB. */
            { const char* pfx = ps3_env_once("SPU_LS_DUMP");
              if (pfx) { char path[512];
                  snprintf(path, sizeof path, "%s_img%d.bin", pfx, j->image_id);
                  FILE* f = fopen(path, "wb");
                  if (f) { fwrite(ls, 1, SPU_LS_SIZE, f); fclose(f);
                      fprintf(stderr, "[spu_workload] wrote local store -> %s\n", path); } } }
            fprintf(stderr, "[spu_workload] async image=%d RETURNED rc=%d "
                    "(job ran to completion, did not loop)\n", j->image_id, rc);
            spu_serial_release();
            /* Retire only after releasing LS ownership below. */
        }
        /* Persistent LS is retained in its taskset slot for the next task; a
         * per-dispatch LS is freed. */
        if (!ts_slot) free(ls);
    }
    if (ts_slot) {
        free(ts_slot->ls); ts_slot->ls=NULL; ts_slot->loaded=0;
#ifdef _WIN32
        ReleaseSRWLockExclusive(&ts_slot->lock);
#else
        pthread_mutex_unlock(&ts_slot->lock);
#endif
    }
    if(j->taskset_ea)spu_taskset_task_exited(j->taskset_ea,j->taskid,init_error);
    free(j);
}

#ifdef _WIN32
static void spu_async_run_windows(void* p) {
    /* A pooled worker can run many persistent tasks over its lifetime.
     * Apply launch policy once per host thread, not once per task. */
    static _Thread_local int host_policy_applied;
    if(!host_policy_applied){ps3_host_sched_apply("SPU",-1);host_policy_applied=1;}
    ps3_thread_name("spu job");
    /* Reserve handler headroom so a stack overflow in lifted SPU code (e.g. a
     * runaway brsl recursion) can actually reach the STACKOVERFLOW reporter
     * instead of killing the process silently with 0x80000001. */
    { ULONG g = 256 * 1024; SetThreadStackGuarantee(&g); }
    spu_async_run((spu_async_job*)p);
    /* Nothing on this stack may stay in the lock-line reserver set. */
    { ULONG_PTR lo, hi; GetCurrentThreadStackLimits(&lo, &hi);
      extern void spu_coh_forget_range(uintptr_t, uintptr_t);
      spu_coh_forget_range((uintptr_t)lo, (uintptr_t)hi);
      spu_mfc_forget_range((uintptr_t)lo, (uintptr_t)hi); }
}
static DWORD WINAPI spu_async_thread(LPVOID p) { spu_async_run_windows(p); return 0; }
#else
static void* spu_async_thread(void* p) { spu_async_run((spu_async_job*)p); return NULL; }
#endif

/* PS3RECOMP_SPU_TASK_POOL=1 (opt-in, Windows/POSIX): run async SPU tasks on reused
 * host threads instead of one new detached thread per task. Every task still
 * starts at once on a thread of its own (see spu_task_pool.h), so a task that
 * waits for another can never be queued behind it. Pool threads keep the
 * 256 MB stack reservation below and exit after 2 s idle. Off: a new thread
 * per task, as before. */
static spu_task_pool s_spu_task_pool = SPU_TASK_POOL_INIT(2000u, (size_t)256u << 20);
static unsigned long long s_spu_task_pool_tasks;   /* for the periodic report */
static int spu_task_pool_enabled(void)
{
    static int on = -1;
    int v = __atomic_load_n(&on, __ATOMIC_RELAXED);
    if (v < 0) {
        const char* e = ps3_env_once("PS3RECOMP_SPU_TASK_POOL");
        v = e && e[0] == '1' && !e[1];
        if (__atomic_exchange_n(&on, v, __ATOMIC_RELAXED) < 0 && v)
            fprintf(stderr, "[spu_workload] async SPU task thread pool on\n");
    }
    return v;
}
static _Thread_local unsigned long long s_wait_exit_ms;
static void spu_async_pool_run(void* p)
{
    s_wait_exit_ms=0;
    /* CRI bootstrap state is per task, not per reused host thread. Reset
     * at the outer dispatch boundary, never on a CRI resume iteration. */
    extern void spu_async_task_reset_thread_state(void);
    spu_async_task_reset_thread_state();
#ifdef _WIN32
    // The same reservation cleanup as the detached worker, before parking.
    spu_async_run_windows(p);
#else
    uintptr_t lo=0,hi=0;
#if defined(__APPLE__)
    hi=(uintptr_t)pthread_get_stackaddr_np(pthread_self());
    size_t bytes=pthread_get_stacksize_np(pthread_self());
    if(bytes<=hi)lo=hi-bytes;
#elif defined(__linux__)
    pthread_attr_t attr;
    if(!pthread_getattr_np(pthread_self(),&attr)){
        void* addr=NULL;size_t bytes=0;
        if(!pthread_attr_getstack(&attr,&addr,&bytes)){
            lo=(uintptr_t)addr;if(bytes<=UINTPTR_MAX-lo)hi=lo+bytes;
        }
        pthread_attr_destroy(&attr);
    }
#endif
    spu_async_run((spu_async_job*)p);
    if(lo&&hi>lo){
        extern void spu_coh_forget_range(uintptr_t,uintptr_t);
        spu_coh_forget_range(lo,hi);
        spu_mfc_forget_range(lo,hi);
    }else{
        // Never reuse an owner whose stack range could not be established.
        spu_task_pool_retire_current();
    }
#endif
}

#define SPU_JOB_PROFILE_SLOTS 512u
typedef struct {
    uint64_t fingerprint;
    uint32_t image_size;
    int image_id;
    uint64_t dispatches, lookup_misses, failed_runs;
    double total_seconds, max_seconds;
    uint64_t phase_runs;
    spu_job_phase_times phases;
} spu_job_profile_entry;

static spu_job_profile_entry s_job_profiles[SPU_JOB_PROFILE_SLOTS];
static atomic_flag s_job_profile_lock = ATOMIC_FLAG_INIT;
static atomic_int s_job_profile_period = ATOMIC_VAR_INIT(-2);
static double s_job_profile_last_report;
static unsigned s_job_profile_overflow;

static int spu_job_profile_period_seconds(void)
{
    int period = atomic_load_explicit(&s_job_profile_period, memory_order_acquire);
    if (period != -2) return period;

    const char* value = getenv("SPU_JOBPROF");
    int parsed = value ? atoi(value) : 0;
    if (parsed < 0) parsed = 0;
    int expected = -2;
    (void)atomic_compare_exchange_strong_explicit(
        &s_job_profile_period, &expected, parsed,
        memory_order_release, memory_order_relaxed);
    return atomic_load_explicit(&s_job_profile_period, memory_order_acquire);
}

/* Phase instrumentation is opt-in even when coarse job profiling is on. */
static int spu_job_phase_enabled(void)
{
    static atomic_int setting = ATOMIC_VAR_INIT(-1);
    int value = atomic_load_explicit(&setting, memory_order_acquire);
    if (value >= 0) return value;
    const char* env = getenv("SPU_JOBPHASE");
    value = env && env[0] == '1' && env[1] == '\0';
    atomic_store_explicit(&setting, value, memory_order_release);
    return value;
}

double spu_job_profile_now(void)
{
#ifdef _WIN32
    static LARGE_INTEGER frequency;
    static volatile LONG frequency_state;
    LONG state = InterlockedCompareExchange(&frequency_state, 1, 0);
    if (state == 0) {
        LARGE_INTEGER value;
        frequency.QuadPart = QueryPerformanceFrequency(&value)
            ? value.QuadPart : 0;
        InterlockedExchange(&frequency_state, 2);
    } else {
        while (InterlockedCompareExchange(&frequency_state, 2, 2) != 2)
            SwitchToThread();
    }
    LARGE_INTEGER counter;
    if (frequency.QuadPart > 0 && QueryPerformanceCounter(&counter))
        return (double)counter.QuadPart / (double)frequency.QuadPart;
#else
    struct timespec now = { 0, 0 };
    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
        return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
#endif
    return 0.0;
}

static void spu_job_profile_record(uint64_t fingerprint, uint32_t image_size,
                                   int image_id, int matched, int completed,
                                   double elapsed, int report_period,
                                   const spu_job_phase_times* phases)
{
    spu_job_profile_entry report[SPU_JOB_PROFILE_SLOTS];
    unsigned report_overflow = 0;
    int should_report = 0;
    uint64_t key = fingerprint ^ ((uint64_t)image_size << 17) ^
                   (uint32_t)image_id;
    unsigned first = (unsigned)((key ^ (key >> 32)) % SPU_JOB_PROFILE_SLOTS);

    while (atomic_flag_test_and_set_explicit(&s_job_profile_lock,
                                              memory_order_acquire)) { }
    unsigned slot = first;
    for (unsigned probe = 0; probe < SPU_JOB_PROFILE_SLOTS; ++probe) {
        spu_job_profile_entry* entry = &s_job_profiles[slot];
        if (entry->image_size == 0 ||
            (entry->fingerprint == fingerprint &&
             entry->image_size == image_size && entry->image_id == image_id))
            break;
        slot = (slot + 1u) % SPU_JOB_PROFILE_SLOTS;
    }

    spu_job_profile_entry* entry = &s_job_profiles[slot];
    if (entry->image_size == 0) {
        entry->fingerprint = fingerprint;
        entry->image_size = image_size;
        entry->image_id = image_id;
    }
    if (entry->fingerprint != fingerprint || entry->image_size != image_size ||
        entry->image_id != image_id) {
        s_job_profile_overflow++;
    } else if (!matched) {
        entry->lookup_misses++;
    } else {
        entry->dispatches++;
        if (!completed) entry->failed_runs++;
        if (phases) {
            entry->phase_runs++;
            entry->phases.lookup += phases->lookup;
            entry->phases.reset += phases->reset;
            entry->phases.stage += phases->stage;
            entry->phases.execute += phases->execute;
            entry->phases.teardown += phases->teardown;
            entry->phases.execute_cpu_samples += phases->execute_cpu_samples;
            entry->phases.execute_cpu_seconds += phases->execute_cpu_seconds;
            entry->phases.execute_cpu_wall += phases->execute_cpu_wall;
        }
        if (elapsed > 0.0) {
            entry->total_seconds += elapsed;
            if (elapsed > entry->max_seconds) entry->max_seconds = elapsed;
        }
    }

    const double now = spu_job_profile_now();
    if (s_job_profile_last_report == 0.0)
        s_job_profile_last_report = now;
    else if (now - s_job_profile_last_report >= report_period) {
        for (unsigned i = 0; i < SPU_JOB_PROFILE_SLOTS; ++i) {
            report[i] = s_job_profiles[i];
            s_job_profiles[i].dispatches = 0;
            s_job_profiles[i].lookup_misses = 0;
            s_job_profiles[i].failed_runs = 0;
            s_job_profiles[i].total_seconds = 0.0;
            s_job_profiles[i].max_seconds = 0.0;
            s_job_profiles[i].phase_runs = 0;
            memset(&s_job_profiles[i].phases, 0, sizeof(s_job_profiles[i].phases));
        }
        report_overflow = s_job_profile_overflow;
        s_job_profile_overflow = 0;
        s_job_profile_last_report = now;
        should_report = 1;
    }
    atomic_flag_clear_explicit(&s_job_profile_lock, memory_order_release);

    if (!should_report) return;
    for (unsigned i = 0; i < SPU_JOB_PROFILE_SLOTS; ++i) {
        const spu_job_profile_entry* item = &report[i];
        if (!item->dispatches && !item->lookup_misses) continue;
        const double average_ms = item->dispatches
            ? item->total_seconds * 1e3 / (double)item->dispatches : 0.0;
        fprintf(stderr,
                "[jobprof] image=%d fp=%016llX size=%u runs=%llu misses=%llu "
                "failed=%llu total=%.2fs avg=%.2fms max=%.2fms\n",
                item->image_id, (unsigned long long)item->fingerprint,
                item->image_size, (unsigned long long)item->dispatches,
                (unsigned long long)item->lookup_misses,
                (unsigned long long)item->failed_runs, item->total_seconds,
                average_ms, item->max_seconds * 1e3);
        if (item->phase_runs)
            fprintf(stderr,
                    "[jobphase] image=%d fp=%016llX runs=%llu lookup=%.3fms "
                    "reset=%.3fms stage=%.3fms execute=%.3fms teardown=%.3fms\n",
                    item->image_id, (unsigned long long)item->fingerprint,
                    (unsigned long long)item->phase_runs, item->phases.lookup * 1e3,
                    item->phases.reset * 1e3, item->phases.stage * 1e3,
                    item->phases.execute * 1e3, item->phases.teardown * 1e3);
        if(item->phases.execute_cpu_samples)
            fprintf(stderr,"[jobcpu] image=%d fp=%016llX samples=%llu execute_wall=%.3fms execute_cpu=%.3fms\n",
                    item->image_id,(unsigned long long)item->fingerprint,
                    (unsigned long long)item->phases.execute_cpu_samples,
                    item->phases.execute_cpu_wall*1e3,item->phases.execute_cpu_seconds*1e3);
    }
    if (report_overflow)
        fprintf(stderr, "[jobprof] profile table full; omitted=%u\n",
                report_overflow);
}

/* JQ workers are long-lived, but may be stopped and restarted. Free the
 * per-thread binary fingerprints when a worker exits. */
#if defined(_MSC_VER)
static __declspec(thread) spu_image_fingerprint_cache s_job_image_cache;
#else
static _Thread_local spu_image_fingerprint_cache s_job_image_cache;
#endif
void spu_workload_job_cache_thread_cleanup(void)
{
    spu_image_fingerprint_cache_destroy(&s_job_image_cache);
}

static int spu_workload_dispatch_job_internal(const uint8_t* image,
                                              uint32_t image_size,
                                              uint32_t job_ea,
                                              uint32_t job_desc_size,
                                              const uint8_t* desc_copy,
                                              spu_immutable_fingerprint* fingerprint)
{
    if (!image || image_size == 0) return 0;

    const int profile_period = spu_job_profile_period_seconds();
    const double profile_start = profile_period ? spu_job_profile_now() : 0.0;
    const uint64_t ft_lookup = desc_copy && PS3_FT_ON() ? ps3_ft_now() : 0;

    uint64_t fp = fingerprint
        ? spu_immutable_fingerprint_get(fingerprint, image, image_size, spu_workload_fingerprint)
        : spu_image_fingerprint_cached(&s_job_image_cache, image, image_size,
                                               spu_workload_fingerprint);
    spu_dump_job_image(spu_job_dump_directory(), fp, image, image_size);
    spu_lifted_entry_fn fn = NULL;
    int image_id = 0;
    spu_job_abi job_abi = { 0u, 20u, 0u, 0u, 0u };
    /* Cache identity only on the lifetime-pinned immutable image, never a
     * guest address or hash alone. Exact registration precedes raw matching;
     * a new registration invalidates either cached result. No misses cached. */
    const char* dispatch_env = ps3_env_once("SPU_JOB_RESOLVED_CACHE");
    const int resolved_cache = fingerprint && dispatch_env &&
        !strcmp(dispatch_env,"1") && !ps3_env_once("SPU_IMAGE_MATCH_TRACE") &&
        s_job_dispatch_epoch;
    const uint32_t epoch = s_job_dispatch_epoch;
    const uint64_t token = resolved_cache ?
        atomic_load_explicit(&fingerprint->dispatch_token,memory_order_acquire) : 0;
    if ((uint32_t)(token >> 32) == epoch && (uint32_t)token) {
        const uint32_t link=(uint32_t)token;
        const unsigned slot=(link & 0x7fffffffu)-1u;
        if ((link & 0x80000000u) && slot < s_raw_region_count) {
            const spu_raw_region* r=&s_raw_regions[slot];
            fn=r->fn;image_id=r->image_id;job_abi=r->job_abi;
        } else if (!(link & 0x80000000u) && slot < s_registry_count &&
                   s_registry[slot].fp==fp) {
            const spu_workload_entry* e=&s_registry[slot];
            fn=e->fn;image_id=e->image_id;job_abi=e->job_abi;
        }
    }
    if (!fn) {
        uint32_t link=0;
        const spu_workload_entry* e=spu_workload_find_exact(fp);
        if (e) {
            fn=e->fn;image_id=e->image_id;job_abi=e->job_abi;
            link=(uint32_t)(e-s_registry)+1u;
        } else {
            unsigned slot=0;
            fn=find_raw_region(image,image_size,&image_id,&job_abi,&slot);
            if(fn)link=0x80000000u|(slot+1u);
        }
        if (resolved_cache && fn && link)
            atomic_store_explicit(&fingerprint->dispatch_token,
                ((uint64_t)epoch<<32)|link,memory_order_release);
    }
    if (ft_lookup) {
        const uint64_t now = ps3_ft_now();
        const uint32_t tid = ps3_ft_host_tid();
        ps3_ft_span(PS3_FT_JOB_PHASE, tid, fn ? (uint32_t)image_id : UINT32_MAX, 0, ft_lookup, now);
        ps3_ft_span(PS3_FT_JQ_IMAGE, tid, (uint32_t)image_id, job_ea, now, now);
    }
    if (!fn) {
        if (profile_period)
            spu_job_profile_record(fp, image_size, -1, 0, 0,
                                   spu_job_profile_now() - profile_start,
                                   profile_period, NULL);
        spu_job_audit(fp, image_size, 0, 0);
        /* Capped: an unlifted job a title dispatches every frame (Tornado
         * Outbreak's Wwise audio jobs) wrote 2 GB of these in three minutes,
         * and the logging itself distorts guest timing. */
        { static atomic_ullong miss_n;
          const unsigned long long n = atomic_fetch_add_explicit(
              &miss_n, 1, memory_order_relaxed) + 1;
          if (n <= 32 || n % 100000 == 0)
            fprintf(stderr, "[spurs-job] dispatch MISS fp=0x%016llX size=%u job=0x%08X (#%llu)\n",
                    (unsigned long long)fp, image_size, job_ea, n); }
        spu_workload_report_miss("SPURS job", fp, image_size, job_ea);
        /* SPU_DUMP_MISS=<dir>: write the unrecognised image out so it can be
         * lifted and registered. SPURS job binaries are raw code+data blobs
         * the title loads from its own data files -- unlike sys_spu_image
         * programs they are NOT embedded ELFs in the EBOOT, so
         * tools/extract_spu_images.py cannot find them. The uncapped writer
         * preserves every distinct image, not just the first 64. */
        { const char* _dir = ps3_env_once("SPU_DUMP_MISS");
          if (_dir && *_dir)
              spu_dump_job_image(_dir, fp, image, image_size); }
        return 0;
    }
    /* Two lines plus two explicit flushes PER JOB. A title running its audio
     * chain does ~1500 jobs/s, so this alone was ~6k writes/s through one FILE
     * lock, and it starved the guest threads competing for that lock badly
     * enough to change what the title does (see ps3_log.h). Milestones stay;
     * the per-job pair is verbose-only. */
    int verbose = ps3_log_verbose();
    if (verbose) {
        fprintf(stderr, "[spurs-job] dispatch HIT fp=0x%016llX image=%d job=0x%08X\n",
                (unsigned long long)fp, image_id, job_ea);
        fflush(stderr);
    }
    spu_job_phase_times phases;
    const int phase_enabled = profile_period && spu_job_phase_enabled();
    const double phase_dispatch_end = phase_enabled ? spu_job_profile_now() : 0.0;
    enum spu_native_job_result native = SPU_NATIVE_JOB_DECLINED;
    /* Only snapshot JQ jobs can bypass LS staging. Keep legacy chain
     * publication and full diagnostic/phase profiling on the lifted path
     * until replacements supply equivalent observation contracts. */
    if (SPU_XRD_NATIVE_JOB_COUNT && desc_copy && !phase_enabled &&
        !spu_job_capture_requested() &&
        !PS3_FT_ON() && !ps3_env_once("SPU_PCSAMPLE")) {
        const spu_native_job_invocation invocation = {
            fp, image, image_size, job_ea, desc_copy, job_desc_size, image_id
        };
        native = spu_native_job_try(spu_xrd_native_jobs, SPU_XRD_NATIVE_JOB_COUNT,
            &invocation, ps3_env_once, SPU_XRD_NATIVE_COMPILED_PROFILE);
    }
    int rc;
    if (native != SPU_NATIVE_JOB_DECLINED) {
        /* Never execute the lifted job after a native execution has started. */
        rc = native == SPU_NATIVE_JOB_COMPLETED ? 0 : -1;
    } else {
        rc = phase_enabled
            ? spu_run_spurs_job_profiled(fn, image_id, job_ea, job_desc_size,
                                         &job_abi, desc_copy ? image : NULL, desc_copy, &phases)
            : desc_copy
            ? spu_run_spurs_job_with_abi_snapshot(
                fn, image_id, job_ea, job_desc_size, &job_abi, image, desc_copy)
            : spu_run_spurs_job_with_abi(
                fn, image_id, job_ea, job_desc_size, &job_abi);
    }
    if (phase_enabled) phases.lookup = phase_dispatch_end - profile_start;
    if (profile_period)
        spu_job_profile_record(fp, image_size, image_id, 1, rc == 0,
                               spu_job_profile_now() - profile_start,
                               profile_period, phase_enabled ? &phases : NULL);
    spu_job_audit(fp, image_size, image_id, rc == 0 ? 1 : -1);
    if (verbose) {
        fprintf(stderr, "[spurs-job] job 0x%08X RETURNED rc=%d\n", job_ea, rc);
        fflush(stderr);
    }
    return rc == 0 ? 1 : 0;
}

/* The asynchronous queue owns immutable copies until this function returns. */
int spu_workload_dispatch_job_snapshot(const uint8_t* image, uint32_t image_size,
                                       uint32_t job_ea, uint32_t job_desc_size,
                                       const uint8_t* job_desc_copy)
{
    if (!job_desc_copy) return 0;
    return spu_workload_dispatch_job_internal(image, image_size, job_ea,
                                               job_desc_size, job_desc_copy, NULL);
}

int spu_workload_dispatch_job_snapshot_shared(const uint8_t* image, uint32_t image_size,
                                       uint32_t job_ea, uint32_t job_desc_size,
                                       const uint8_t* job_desc_copy,
                                       spu_immutable_fingerprint* fingerprint)
{
    if (!job_desc_copy || !fingerprint) return 0;
    return spu_workload_dispatch_job_internal(image, image_size, job_ea,
                                               job_desc_size, job_desc_copy, fingerprint);
}

int spu_workload_dispatch_job(const uint8_t* image, uint32_t image_size,
                              uint32_t job_ea, uint32_t job_desc_size)
{
    return spu_workload_dispatch_job_internal(image, image_size, job_ea,
                                               job_desc_size, NULL, NULL);
}

/* RPCS3_REFERENCE_REVIEWED: this host wait/wake path implements the documented
 * SPURS syscall contract in local code; targeted review did not establish a
 * copied RPCS3 body.
 * See docs/RPCS3_LICENSE_AUDIT.md. This is not license clearance.
 * ---- SPURS task signal channel (real WAIT_SIGNAL semantics) --------------
 *
 * Mirrors the kernel/RPCS3 contract (spursTasksetProcessSyscall):
 *   - _cellSpursSendSignal / cellSpursEventFlagSet mark the task's bit in the
 *     taskset's `signalled` bitset (BE, in the GUEST CellSpursTaskset) and
 *     wake it if sleeping.
 *   - The WAIT_SIGNAL taskset syscall consumes a pending signal, or sleeps
 *     the task until one arrives (POLL_SIGNAL-then-wait, no lost wakeups:
 *     the guest bit is set under the same lock the waiter checks it).
 * The bitset is guest state (SPU-visible); the host lock/condvar exist only
 * to block and wake the task's host thread. */
#include "../../libs/spurs/spurs_taskset.h"
#include "spu_coherency.h"

#ifdef _WIN32
static SRWLOCK            s_sig_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE s_sig_cv;   /* zero-init == CONDITION_VARIABLE_INIT */
#else
static pthread_mutex_t s_sig_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_sig_cv   = PTHREAD_COND_INITIALIZER;
#endif

/* Which (taskset, task) pairs are currently parked in WAIT_SIGNAL.
 *
 * A PPU->SPU event-flag Set must be able to reach a task that parked WITHOUT
 * registering a wait slot in the flag: our Set path only signalled tasks listed
 * in the flag`s `used` bitmask, so such a task slept forever while the producer`s
 * memory looked perfectly intact. Same failure class canersaka documented for
 * SPURS queues in Yakuza Dead Souls ("the HLE previously woke only its host
 * condvar, which lifted SPU consumer tasks never wait on").
 *
 * ponytail: deliberately lock-free and racy. A missed entry costs one 1s poll
 * timeout in the waiter; a stale entry costs one spurious signal, which is safe
 * because signals are LATCHED in guest state (CSTS_SIGNALLED) and every wait
 * loop re-checks its own predicate. Add a lock only if this ever needs to be
 * authoritative rather than a hint. */
void spu_taskset_signal_task(uint32_t taskset_ea, uint32_t taskId);  /* defined below */

#define SPU_PARKED_MAX 64
static volatile uint64_t s_parked[SPU_PARKED_MAX];   /* (taskset<<32)|(taskId+1), 0 = free */
static volatile uint32_t s_parked_obj[SPU_PARKED_MAX];  /* LS[0x2FD0] wait object, 0 = unknown */
/* Bounds for spu_taskset_line_committed, which runs after every successful
 * PUTLLC/PUTLLUC on every SPU. Both are hints in the same racy sense as the
 * table, but err only towards visiting more:
 *  - s_parked_count: entries published and not yet removed. Raised after the
 *    key is stored and lowered only by the remove that clears that key, so a
 *    task that is parked is always counted. (Two adds racing for one free slot
 *    lose a key and leave the count one high for good; that costs scans, not
 *    wakes.)
 *  - s_parked_hw: one past the highest slot ever used. Raised before the key
 *    is stored and never lowered, so every parked task is below it whatever
 *    else is being parked or unparked at the same time. Slots are taken
 *    first-free, so it stays at the peak number of tasks parked at once. */
static volatile int s_parked_count;
static volatile int s_parked_hw;

/* Tasks that have waited for a signal at least once: they work in rounds, a
 * signal starts one and the next WAIT_SIGNAL ends it. A task that never waits
 * (a decoder streaming on its own) is not one, so it holds nothing up.
 * Same racy-hint rules as s_parked; an entry leaves when its task exits. */
#define SPU_ROUND_MAX 64
static volatile uint64_t s_round[SPU_ROUND_MAX];   /* (taskset<<32)|(taskId+1), 0 = free */

static void spu_round_note(uint64_t key)
{
    int free_slot = -1;
    for (int i = 0; i < SPU_ROUND_MAX; i++) {
        if (s_round[i] == key) return;
        if (s_round[i] == 0 && free_slot < 0) free_slot = i;
    }
    if (free_slot >= 0) s_round[free_slot] = key;
}

void spu_taskset_round_drop(uint32_t taskset_ea, uint32_t taskId)
{
    const uint64_t key = ((uint64_t)taskset_ea << 32) | (uint64_t)(taskId + 1);
    for (int i = 0; i < SPU_ROUND_MAX; i++)
        if (s_round[i] == key) s_round[i] = 0;
}

/* How many round tasks are busy: out of WAIT_SIGNAL, or parked with their
 * signal bit set (woken, not yet running: the bit is cleared after the wait
 * returns). The first busy one is returned in *taskset_ea / *taskId.
 * GCM_REPORT_SPU_HOLD_MS holds the RSX's next report while this is non-zero. */
int spu_taskset_round_busy(uint32_t* taskset_ea, uint32_t* taskId)
{
    int busy = 0;
    for (int i = 0; i < SPU_ROUND_MAX; i++) {
        const uint64_t key = s_round[i];
        if (!key) continue;
        int parked = 0;
        const int hw = __atomic_load_n(&s_parked_hw, __ATOMIC_RELAXED);
        for (int j = 0; j < hw && !parked; j++) parked = s_parked[j] == key;
        const uint32_t ts = (uint32_t)(key >> 32), tid = (uint32_t)key - 1u;
        if (parked && !spurs_bitset_test(ts + CSTS_SIGNALLED, tid)) continue;
        if (!busy++ && taskset_ea) { *taskset_ea = ts; *taskId = tid; }
    }
    return busy;
}

void spu_taskset_parked_add(uint32_t taskset_ea, uint32_t taskId, uint32_t wait_obj)
{
    uint64_t key = ((uint64_t)taskset_ea << 32) | (uint64_t)(taskId + 1);
    spu_round_note(key);
    for (int i = 0; i < SPU_PARKED_MAX; i++)
        if (s_parked[i] == 0) {
            int hw = __atomic_load_n(&s_parked_hw, __ATOMIC_RELAXED);
            while (hw <= i && !__atomic_compare_exchange_n(&s_parked_hw, &hw, i + 1, 1,
                                                           __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
            /* Claim the slot: two tasks parking at once found the same free
             * one, and the second store left the first task unlisted -- "not
             * parked" for as long as it waited. */
            uint64_t expect = 0;
            if (!__atomic_compare_exchange_n(&s_parked[i], &expect, key, 0,
                                             __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) continue;
            s_parked_obj[i] = wait_obj;
            __atomic_fetch_add(&s_parked_count, 1, __ATOMIC_RELAXED);
            return;
        }
}

void spu_taskset_parked_del(uint32_t taskset_ea, uint32_t taskId)
{
    uint64_t key = ((uint64_t)taskset_ea << 32) | (uint64_t)(taskId + 1);
    for (int i = 0; i < SPU_PARKED_MAX; i++)
        if (s_parked[i] == key) {
            s_parked_obj[i] = 0;   /* "unknown" until the next owner sets its own */
            __atomic_store_n(&s_parked[i], 0, __ATOMIC_RELEASE);
            __atomic_fetch_sub(&s_parked_count, 1, __ATOMIC_RELAXED);
            return;
        }
}

/* Event bits owed to a task, keyed by the OBJECT it waits on (flag - 0x80).
 *
 * Writing the bits at Set time loses a race: the guest reads them from
 * object+0x30 immediately on resuming, and a task that took the latched-wake
 * path was never parked for the Set to target. So the Set only RECORDS what is
 * owed, and the WAIT_SIGNAL handler writes it into guest memory just before it
 * hands control back -- at which point the guest cannot yet have read it. */
#define SPU_EFBITS_MAX 16
static volatile uint32_t s_efbits_obj[SPU_EFBITS_MAX];
static volatile uint32_t s_efbits_val[SPU_EFBITS_MAX];

void spu_ef_bits_post(uint32_t obj, uint16_t bits)
{
    if (!obj) return;
    for (int i = 0; i < SPU_EFBITS_MAX; i++)
        if (s_efbits_obj[i] == obj) { s_efbits_val[i] |= bits; return; }
    for (int i = 0; i < SPU_EFBITS_MAX; i++)
        if (s_efbits_obj[i] == 0) { s_efbits_val[i] = bits; s_efbits_obj[i] = obj; return; }
}

/* Take (and clear) whatever is owed to `obj`. 0 = nothing pending. */
uint16_t spu_ef_bits_take(uint32_t obj)
{
    if (!obj) return 0;
    for (int i = 0; i < SPU_EFBITS_MAX; i++)
        if (s_efbits_obj[i] == obj) {
            uint16_t v = (uint16_t)s_efbits_val[i];
            s_efbits_obj[i] = 0; s_efbits_val[i] = 0;
            return v;
        }
    return 0;
}

/* A direction-2 Set that finds NOBODY parked yet is a lost wakeup: the task
 * parks a moment later and sleeps through the signal it was meant to get. Latch
 * one pending wake per taskset; the next task to park consumes it instead of
 * sleeping. One bit, not a counter -- SPURS signals are latched, not queued, so
 * two Sets before a park must not buy two passes through the wait. */
#define SPU_WAKE_LATCH_MAX 16
static volatile uint32_t s_wake_latch[SPU_WAKE_LATCH_MAX];   /* taskset EA, 0 = free */

void spu_taskset_latch_wake(uint32_t taskset_ea)
{
    if (!taskset_ea) return;
    for (int i = 0; i < SPU_WAKE_LATCH_MAX; i++)
        if (s_wake_latch[i] == taskset_ea) return;          /* already latched */
    for (int i = 0; i < SPU_WAKE_LATCH_MAX; i++)
        if (s_wake_latch[i] == 0) { s_wake_latch[i] = taskset_ea; return; }
}

/* Consume a latched wake for this taskset. Returns 1 if one was pending. */
int spu_taskset_consume_wake(uint32_t taskset_ea)
{
    if (!taskset_ea) return 0;
    for (int i = 0; i < SPU_WAKE_LATCH_MAX; i++)
        if (s_wake_latch[i] == taskset_ea) { s_wake_latch[i] = 0; return 1; }
    return 0;
}

/* Signal every task of `taskset_ea` currently parked. Returns how many. */
/* Wake only the task parked on `wait_obj` (0 = any task of the taskset).
 * The guest names its wait object in the WAIT_SIGNAL argument, and for YDKJ`s
 * CRI tasks the flag the PPU sets is exactly wait_obj + 0x80 -- so a Set can
 * address the one task that was waiting for it instead of every parked task. */
int spu_taskset_signal_parked_obj(uint32_t taskset_ea, uint32_t wait_obj)
{
    if (!taskset_ea) return 0;
    int n = 0;
    for (int i = 0; i < SPU_PARKED_MAX; i++) {
        uint64_t k = s_parked[i];
        if (!k || (uint32_t)(k >> 32) != taskset_ea) continue;
        if (wait_obj && s_parked_obj[i] && s_parked_obj[i] != wait_obj) continue;
        spu_taskset_signal_task(taskset_ea, (uint32_t)(k & 0xFFFFFFFFu) - 1u);
        n++;
    }
    return n;
}

/* Set or clear a task's bit in the guest `signalled` bitset from a host thread.
 *
 * SPU tasks update this same line with GETLLAR/PUTLLC (a task signalling
 * another, or a barrier releasing its waiters), and those commits are
 * serialised by the lock-line lock, not by s_sig_lock. vm_write32 takes that
 * lock for the store, but the vm_read32 before it was outside it, so an SPU
 * commit landing between the read and the write was overwritten with the stale
 * word. Twisted Metal's post-FX barrier lost a wake exactly so: the releaser set
 * task 4's bit, task 3's thread cleared its own bit from a word read just
 * before, task 4 slept forever and the frame label stopped advancing after two
 * frames. Do the whole read-modify-write under the lock, as a PPU atomic would,
 * and drop every reservation on the line. */
static void spu_signalled_update(uint32_t taskset_ea, uint32_t taskId, int set)
{
    extern void spu_lockline_lock(void); extern void spu_lockline_unlock(void);
    extern void spu_coh_notify_write(uint32_t);
    extern uint8_t* vm_base;
    /* Raw guest bytes, not vm_read32/vm_write32: vm_write32 takes the lock-line
     * lock itself when an SPU has the line reserved, and the lock does not
     * nest. */
    const uint32_t word = taskset_ea + CSTS_SIGNALLED + (taskId / 32u) * 4u;
    const uint32_t mask = (1u << 31) >> (taskId % 32u);
    uint8_t* p = vm_base + word;
    spu_lockline_lock();
    uint32_t v = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    v = set ? (v | mask) : (v & ~mask);
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
    spu_coh_notify_write(word);
    spu_lockline_unlock();
}

/* Wake WAIT_SIGNAL sleepers when the signalled line is written, including by
 * guest SPU/PPU atomics that bypass spu_taskset_signal_task. Coherence calls
 * this with lock-line held; the guest bit remains the only predicate. */
static void spu_taskset_wake_written(void* opaque)
{
    (void)opaque;
#ifdef _WIN32
    AcquireSRWLockExclusive(&s_sig_lock);
    WakeAllConditionVariable(&s_sig_cv);
    ReleaseSRWLockExclusive(&s_sig_lock);
#else
    pthread_mutex_lock(&s_sig_lock);
    pthread_cond_broadcast(&s_sig_cv);
    pthread_mutex_unlock(&s_sig_lock);
#endif
}

/* Deliver a signal to a task (callable from any PPU/host thread). */
void spu_taskset_signal_task(uint32_t taskset_ea, uint32_t taskId)
{
    if (!taskset_ea || taskId >= 128) return;
    /* Update before taking s_sig_lock: watched-line notifications run under
     * lock-line and take s_sig_lock, so lock-line must never nest inside it. */
    spu_signalled_update(taskset_ea, taskId, 1);
    spu_taskset_wake_written(NULL);
    { static int _n = 0; if (PS3_LOG_FIRST(_n, 24))
        fprintf(stderr, "[spu_workload] signal task %u (taskset 0x%08X)\n",
                taskId, taskset_ea); fflush(stderr); }
    /* SPU_SIG_STATS=1: signals per second per (taskset, task, caller). */
    { static int s_on = -1; if (s_on < 0) s_on = ps3_env_once("SPU_SIG_STATS") ? 1 : 0;
      if (s_on) {
          static uint32_t ts[32], tk[32]; static uintptr_t ca[32]; static unsigned cnt[32];
          static unsigned long long t0;
          extern unsigned long long ps3_ms_now(void);
          const uintptr_t c = (uintptr_t)__builtin_return_address(0);
          for (int i = 0; i < 32; i++) {
              if (cnt[i] && ts[i] == taskset_ea && tk[i] == taskId && ca[i] == c) { cnt[i]++; break; }
              if (!cnt[i] && !ts[i]) { ts[i] = taskset_ea; tk[i] = taskId; ca[i] = c; cnt[i] = 1; break; }
          }
          unsigned long long now = ps3_ms_now();
          if (!t0) t0 = now;
          if (now - t0 >= 5000) {
              for (int i = 0; i < 32 && ts[i]; i++) {
                  fprintf(stderr, "[sig-stats] taskset=0x%08X task=%u caller=%p %.1f/s\n",
                          ts[i], tk[i], (void*)ca[i], cnt[i] * 1000.0 / (now - t0));
                  cnt[i] = 0; ts[i] = 0;
              }
              t0 = now;
          }
      } }
}

/* A successful PUTLLC/PUTLLUC committed the 128-byte guest line `line`.
 *
 * A task signalling another task does it on the SPU, as libspurs does: a
 * GETLLAR/PUTLLC loop that sets the target's bit in the taskset's signalled
 * bitset. That updates the guest bit the waiter checks but never touches
 * s_sig_cv, so the parked task only saw it when its 1 s timed wait ran out.
 * Twisted Metal's post-FX pipeline chains its six tasks this way several
 * times a frame and took 4 s or more per frame. Wake the waiters whenever a
 * line holding a parked taskset's signalled bitset is committed; a commit
 * that did not signal them only costs a spurious wake, which the wait loop
 * re-checks. */
/* Every taskset created through cellSpursCreateTaskset/Taskset2. An SPU task
 * creates a task the way the SPU task library does: it sets the task's
 * enabled and pending bits with a PUTLLC on the taskset's first line. Nothing
 * here started such a task unless a task of that same taskset exited later,
 * and the task that creates one usually belongs to another taskset. God of War:
 * Ascension's particle work runs in two phases: the last of five tasks in one
 * taskset creates the next five in a sibling, and the main thread waits for
 * them. */
void spu_taskset_register(uint32_t ea)
{
    ts_lock();ts_record* p=ts_get(ea);
    if(p)__atomic_store_n(&p->registered,1,__ATOMIC_RELEASE);
    ts_unlock();
}

void spu_taskset_line_committed(uint32_t line)
{
    /* A commit to a taskset's first line (its bitsets) may have created a
     * task: start whatever is enabled, ready or pending, and not running. */
    {
        ts_record* p=ts_find(line);
        if(p&&__atomic_load_n(&p->registered,__ATOMIC_ACQUIRE))spu_taskset_start_pending(line);
    }
    /* Nothing parked -- the whole run, for a title that never parks a taskset
     * task -- costs one load instead of a 64-slot scan; otherwise only the
     * slots below the high-water mark can hold a parked task. Slot order, and
     * so the first match, is that of the full scan. */
    if (!__atomic_load_n(&s_parked_count, __ATOMIC_RELAXED)) return;
    const int n = __atomic_load_n(&s_parked_hw, __ATOMIC_RELAXED);
    for (int i = 0; i < n; i++) {
        const uint64_t k = s_parked[i];
        if (!k || (((uint32_t)(k >> 32) + CSTS_SIGNALLED) & ~127u) != line) continue;
#ifdef _WIN32
        AcquireSRWLockExclusive(&s_sig_lock);
        WakeAllConditionVariable(&s_sig_cv);
        ReleaseSRWLockExclusive(&s_sig_lock);
#else
        pthread_mutex_lock(&s_sig_lock);
        pthread_cond_broadcast(&s_sig_cv);
        pthread_mutex_unlock(&s_sig_lock);
#endif
        return;
    }
}

/* WAIT_SIGNAL from the task side (runs ON the task's host thread, called by
 * the 0xA70 taskset-syscall intercept). Consumes a pending signal or blocks
 * until one is delivered. Returns 0 (the syscall's success rc). */
/* #894: optional shorter fallback interval for a missed signal wake.
 * Keep the guest bit authoritative and measure diagnostics in wall time. */
static int spu_signal_poll_interval(void)
{
    static atomic_int cached = ATOMIC_VAR_INIT(0);
    int ms = atomic_load_explicit(&cached, memory_order_relaxed);
    if (!ms) {
        const char* e = ps3_env_once("PS3RECOMP_SPU_SIGNAL_POLL_MS");
        long n = e && *e ? strtol(e, NULL, 10) : 1000;
        ms = n < 1 ? 1 : n > 1000 ? 1000 : (int)n;
        atomic_store_explicit(&cached, ms, memory_order_relaxed);
    }
    return ms;
}
static int spu_signal_wait_tick(unsigned long long start, unsigned* secs,
        uint32_t task_id, uint32_t taskset_ea, unsigned drain)
{
    extern unsigned long long ps3_ms_now(void);
    const unsigned elapsed = (unsigned)((ps3_ms_now() - start) / 1000ull);
    if (elapsed > *secs) {
        *secs = elapsed;
        static atomic_uint reports;
        if (atomic_fetch_add_explicit(&reports, 1, memory_order_relaxed) < 16u)
            fprintf(stderr, "[spu_workload] task %u (taskset 0x%08X) sleeping %us in WAIT_SIGNAL\n",
                    task_id, taskset_ea, elapsed);
    }
    return drain && *secs >= drain;
}

int spu_taskset_wait_signal(uint32_t taskset_ea, uint32_t taskId)
{
    if (!taskset_ea || taskId >= 128) return 0;
    /* ran= is the wall time this task spent OUT of the wait (decode/mix work
     * per round) -- decisive for "is the Bink decode CPU-bound". TLS: each
     * task runs on its own host thread. */
    
    { extern unsigned long long ps3_ms_now(void);
      unsigned long long _now = ps3_ms_now();
      static unsigned _n = 0; if (_n++ < 200 || (_n % 500) == 0)   /* unsigned: periodic, wrapping is defined */
        fprintf(stderr, "[spu_workload] WAIT_SIGNAL#%u enter task=%u taskset=0x%08X ran=%llums\n",
                _n, taskId, taskset_ea,
                s_wait_exit_ms ? (_now - s_wait_exit_ms) : 0ull); }
    /* LBP_SYNC_ACK: taskset sync-lane bookkeeping. On real SPURS the taskset
     * POLICY MODULE advances the per-SPU progress lanes (sync+0x40+16*row:
     * ticket u16 @+0, consumer lanes @+2..) as tasks are processed; our HLE
     * runs the task on a dedicated thread and re-runs the PM ~never, so the
     * lanes froze and the skip path's min-of-lanes barrier (sub_4D3730) hung
     * forever. A task ENTERING WAIT_SIGNAL has by definition drained all work
     * dispatched to it, so advancing the active lanes to the published ticket
     * here is semantically the PM's bookkeeping, batched. Validation gate. */
    if (ps3_env_once("LBP_SYNC_ACK")) {
        extern uint32_t g_barrier_sync_watch;
        uint32_t b = g_barrier_sync_watch;
        if (b) {
            for (int row = 0; row < 4; row++) {
                uint32_t p = b + 0x40 + 16u * (uint32_t)row;
                extern uint8_t* vm_base;
                uint16_t ticket = (uint16_t)((vm_base[p] << 8) | vm_base[p+1]);
                for (int lane = 0; lane < 7; lane++) {
                    uint32_t la = p + 2 + 2u * (uint32_t)lane;
                    uint16_t cur = (uint16_t)((vm_base[la] << 8) | vm_base[la+1]);
                    if (cur != 0xFFFF && cur < ticket) {
                        vm_base[la]   = (uint8_t)(ticket >> 8);
                        vm_base[la+1] = (uint8_t)ticket;
                    }
                }
            }
            { static int _a = 0; if (PS3_LOG_FIRST(_a, 8))
                fprintf(stderr, "[sync-ack] lanes advanced to tickets (sync=0x%08X)\n", b); }
        }
    }
    unsigned secs = 0;
    /* LBP_WS_DRAIN=<secs>: EXPERIMENT (general work-drained approximation).
     * A task ENTERING WAIT_SIGNAL has drained the work dispatched to it. In our
     * one-shot SPU model the producer task ran to completion already, so the
     * signal never arrives and the consumer blocks forever (movie/audio/loading
     * deadlock). If set, after <secs> of no real signal we RETURN rc=0 as if the
     * kernel resumed the task with "no pending work" -- lets it run its post-wait
     * path (complete its loop / set completion flags) instead of hanging. 0/unset
     * keeps the block-forever behaviour. Reversible, opt-in. */
    unsigned drain = 0; { const char* e = ps3_env_once("LBP_WS_DRAIN"); if (e) { drain = (unsigned)atoi(e); if (!drain) drain = 1; } }
    int drained = 0;
    /* Release the global SPU-serial lock while parked so another SPU task can
     * run (and possibly signal us); re-acquired before returning to resume. */
    spu_serial_release();
    const int poll_ms = spu_signal_poll_interval();
    extern unsigned long long ps3_ms_now(void);
    const unsigned long long wait_start = ps3_ms_now();
    spu_coh_watch watch;
    spu_lockline_lock();
    spu_coh_watch_add(&watch, taskset_ea + CSTS_SIGNALLED, spu_taskset_wake_written, NULL);
    spu_lockline_unlock();
#ifdef _WIN32
    AcquireSRWLockExclusive(&s_sig_lock);
    while (!spurs_bitset_test(taskset_ea + CSTS_SIGNALLED, taskId)) {
        /* Check the elapsed time even after a successful unrelated wake.
         * The loop predicate gives a real guest signal priority over drain. */
        if (spu_signal_wait_tick(wait_start, &secs, taskId, taskset_ea, drain)) {
            drained = 1; break;
        }
        SleepConditionVariableSRW(&s_sig_cv, &s_sig_lock, (DWORD)poll_ms, 0);
    }
    ReleaseSRWLockExclusive(&s_sig_lock);
#else
    pthread_mutex_lock(&s_sig_lock);
    while (!spurs_bitset_test(taskset_ea + CSTS_SIGNALLED, taskId)) {
        if (spu_signal_wait_tick(wait_start, &secs, taskId, taskset_ea, drain)) {
            drained = 1; break;
        }
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += (long)poll_ms * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_nsec -= 1000000000L; ++ts.tv_sec; }
        pthread_cond_timedwait(&s_sig_cv, &s_sig_lock, &ts);
    }
    pthread_mutex_unlock(&s_sig_lock);
#endif
    spu_lockline_lock();
    spu_coh_watch_remove(&watch);
    spu_lockline_unlock();
    /* Signals coalesce in the bit, so consuming it outside s_sig_lock loses none. */
    if (!drained) spu_signalled_update(taskset_ea, taskId, 0);
    if (drained) { static int _d = 0; if (PS3_LOG_FIRST(_d, 24))
        fprintf(stderr, "[spu_workload] task %u (taskset 0x%08X) WS_DRAIN resume "
                "after %us (no signal)\n", taskId, taskset_ea, secs); fflush(stderr); }
    spu_serial_acquire();       /* resume: re-take the serial lock */
    { extern unsigned long long ps3_ms_now(void);
      s_wait_exit_ms = ps3_ms_now(); }   /* stamp for the next entry's ran= */
    return 0;
}

/* Legacy diagnostic dispatch uses the last-created task. Production taskset
 * callers pass identity explicitly, since another PPU can create a task while
 * a scan is handing an older task to its host worker. */
int spu_workload_dispatch_async(const uint8_t* image, uint32_t image_size,
                                uint32_t args_ea)
{
    extern uint32_t g_ydkj_real_taskset_ea, g_ydkj_real_taskid;
    return spu_workload_dispatch_task_async(image, image_size, args_ea,
                                            g_ydkj_real_taskset_ea, g_ydkj_real_taskid);
}

int spu_workload_dispatch_task_async_ex(const uint8_t* image, uint32_t image_size,
                                       uint32_t args_ea, uint32_t taskset_ea,
                                       uint32_t taskid)
{
    int claim=ts_claim_dispatch(taskset_ea,taskid);
    if(claim<0)return SPU_TASK_DISPATCH_HOST_ERROR;
    if(!claim)return SPU_TASK_DISPATCH_STARTED;
    if (!image || image_size == 0) {
        spu_taskset_state(taskset_ea,taskid,TS_UNAVAILABLE);
        return SPU_TASK_DISPATCH_UNAVAILABLE;
    }

    uint64_t fp = spu_workload_fingerprint_cached(image, image_size);
    spu_dump_job_image(spu_job_dump_directory(), fp, image, image_size);
    spu_lifted_entry_fn fn = NULL;
    int image_id = 0;
    const spu_workload_entry* e = spu_workload_find_exact(fp);
    if (e) { fn = e->fn; image_id = e->image_id; }
    if (!fn) {
        /* SPU_DUMP_MISS also applies here. The sync path has written the
         * unrecognised image out for a while and the async path did not, so a
         * workload policy module -- which is always dispatched async, being a
         * persistent worker -- could only ever report a fingerprint you had no
         * way to resolve. These blobs are not ELFs in the EBOOT, so this dump
         * is the only place their bytes exist. */
        { const char* _dir = ps3_env_once("SPU_DUMP_MISS");
          if (_dir && *_dir)
              spu_dump_job_image(_dir, fp, image, image_size); }
        fprintf(stderr, "[spu_workload] async dispatch MISS fp=0x%016llX size=%u\n",
                (unsigned long long)fp, image_size);
        spu_workload_report_miss("async task", fp, image_size, args_ea);
        spu_taskset_state(taskset_ea,taskid,TS_UNAVAILABLE);
        return SPU_TASK_DISPATCH_UNAVAILABLE;
    }

    spu_async_job* j = (spu_async_job*)malloc(sizeof(*j));
    if (!j) return SPU_TASK_DISPATCH_HOST_ERROR;
    j->image = image; j->image_size = image_size; j->args_ea = args_ea;
    j->fn = fn; j->image_id = image_id;
    /* Task ownership belongs to this submission, including delayed execution
     * and CRI context construction. Never re-read the last-created globals. */
    j->taskset_ea = taskset_ea;
    j->taskid = taskid;
    /* Mark the task running NOW, not when its thread starts: in that gap another
     * task's exit saw it ready-but-not-running and started it a second time
     * (Twisted Metal's level-load inflate tasks each ran twice, concurrently). */
    /* SUBMITTED was claimed before host launch. */
    /* Capture the SPURS task r3 NOW (PPU thread, synchronous) from the game's
     * descriptor at eaContext+0x10 = {0x40-marker handle, workload EAs}; the
     * async SPU thread reading it later would race the PPU stack. word1 is
     * overridden to args_ea (eaContext) in spu_run_lifted_job_abi. */
    j->have_r3 = 0;
    if (args_ea) {
        extern uint8_t* vm_base;
        const uint8_t* c = vm_base + args_ea + 0x10;
        for (int k = 0; k < 4; k++)
            j->r3[k] = ((uint32_t)c[k*4]<<24)|((uint32_t)c[k*4+1]<<16)|
                       ((uint32_t)c[k*4+2]<<8)|c[k*4+3];
        if ((j->r3[0] >> 16) == 0x40) j->have_r3 = 1;   /* valid marker */
    }

    fprintf(stderr,
        "[spu_workload] dispatch HIT (async) fp=0x%016llX args=0x%08X image=%d -> spawning thread\n",
        (unsigned long long)fp, args_ea, image_id);
    if (args_ea) { extern uint8_t* vm_base; const uint8_t* c = vm_base + args_ea;
        static int _d=0; if (PS3_LOG_FIRST(_d, 1)) {
            /* Dump a larger window of the task context buffer + scan for any word
             * that looks like the LS[0xBEC0] target (i.e. a small LS-range value),
             * to see if the kernel-restored LS data lives here (real game data). */
            /* The policy module restores the task context from a save buffer into
             * LS 0xB200; LS[0xBEC0] = ctxbuf + 0xCC0. Check the heap-EA candidates
             * in the descriptor for a save buffer whose +0xCC0/+0xCC8 holds a
             * small LS pointer (a valid P for LS[0xBEC8]). */
            uint32_t cand[5];
            cand[0]=((uint32_t)c[0x14]<<24)|((uint32_t)c[0x15]<<16)|((uint32_t)c[0x16]<<8)|c[0x17];
            cand[1]=((uint32_t)c[0x1C]<<24)|((uint32_t)c[0x1D]<<16)|((uint32_t)c[0x1E]<<8)|c[0x1F];
            cand[2]=((uint32_t)c[0x98]<<24)|((uint32_t)c[0x99]<<16)|((uint32_t)c[0x9A]<<8)|c[0x9B];
            cand[3]=((uint32_t)c[0xB8]<<24)|((uint32_t)c[0xB9]<<16)|((uint32_t)c[0xBA]<<8)|c[0xBB];
            cand[4]=((uint32_t)c[0x16C]<<24)|((uint32_t)c[0x16D]<<16)|((uint32_t)c[0x16E]<<8)|c[0x16F];
            for (int ci=0; ci<5; ci++) {
                uint32_t ea=cand[ci]; if (!ea || ea>=0x10000000) continue;
                const uint8_t* b = vm_base + ea + 0xCC0;
                fprintf(stderr, "[ctxbuf cand 0x%08X +0xCC0]:", ea);
                for (int k=0;k<0x20;k+=4) {
                    uint32_t w=((uint32_t)b[k]<<24)|((uint32_t)b[k+1]<<16)|((uint32_t)b[k+2]<<8)|b[k+3];
                    fprintf(stderr, " %08X%s", w, (w>0&&w<0x40000)?"<LS":"");
                }
                fprintf(stderr, "\n");
            } } }

    if (spu_task_pool_enabled()) {
        if (!spu_task_pool_submit(&s_spu_task_pool, &j->pool_item, spu_async_pool_run, j)) {
            free(j);
            return SPU_TASK_DISPATCH_HOST_ERROR;
        }
        const unsigned long long n = __atomic_add_fetch(&s_spu_task_pool_tasks, 1, __ATOMIC_RELAXED);
        if (n == 1 || n % 2000 == 0) {
            spu_task_pool_lock(&s_spu_task_pool);
            fprintf(stderr, "[spu_workload] task pool: tasks=%llu reused=%llu created=%llu retired=%llu threads=%u\n",
                    n, s_spu_task_pool.reused, s_spu_task_pool.created,
                    s_spu_task_pool.retired, s_spu_task_pool.threads);
            spu_task_pool_unlock(&s_spu_task_pool);
        }
        return 1;
    }
#ifdef _WIN32
    /* 256MB RESERVE (not commit): the Bink SPU decoder's per-macroblock brsl
     * chains are deep host call chains with fat lifted frames -- a 1MB stack
     * blew the guard page (STATUS_GUARD_PAGE_VIOLATION 0x80000001, silent
     * process death) the moment the real decode path first executed. */
    HANDLE th = CreateThread(NULL, 256u << 20, spu_async_thread, j,
                             STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!th) { free(j); return SPU_TASK_DISPATCH_HOST_ERROR; }
    CloseHandle(th);   /* detached */
#else
    /* Same 256 MB reservation, for the same reason: pthread stacks are
     * mmap'd and committed on touch, so this reserves address space rather
     * than memory. The default is 512 KB on Darwin, half the 1 MB that blew
     * the guard page above. */
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    int prc = EINVAL;
    if (pthread_attr_setstacksize(&attr, 256u << 20) == 0)
        prc = pthread_create(&th, &attr, spu_async_thread, j);
    pthread_attr_destroy(&attr);
    /* A host that will not reserve that much still gets the thread, on the
     * default stack: a shallow SPU job runs there, and a deep one dying
     * beats never dispatching at all. */
    if (prc != 0)
        prc = pthread_create(&th, NULL, spu_async_thread, j);
    if (prc != 0) { free(j); return SPU_TASK_DISPATCH_HOST_ERROR; }
    pthread_detach(th);
#endif
    return 1;
}

/* Preserve the bool API. A caller without creation ownership may retry on a
 * later scheduler scan; it may not destroy someone else's guest task. */
int spu_workload_dispatch_task_async(const uint8_t* image, uint32_t image_size,
                                     uint32_t args_ea, uint32_t taskset_ea, uint32_t taskid)
{
    int rc=spu_workload_dispatch_task_async_ex(image,image_size,args_ea,taskset_ea,taskid);
    if(rc==SPU_TASK_DISPATCH_HOST_ERROR&&taskset_ea&&taskid<128){
        ts_lock();ts_retire_locked(taskset_ea,taskid,0x80010004u);ts_unlock();
    }
    return rc==SPU_TASK_DISPATCH_STARTED;
}
