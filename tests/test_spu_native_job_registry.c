#include "../runtime/spu/spu_native_jobs_xrd.h"
#include <assert.h>
#include <stdio.h>

static const uint8_t image[] = {1, 2, 3, 4};
static const uint8_t wrong_image[] = {1, 2, 3, 5};
static const uint8_t descriptor[] = {0x42};
static const uint8_t wrong_descriptor[] = {0x43};
static const char* individual;
static const char* profile;
static int verifies, preflights, executions, lifted, failure;
static const char* lookup(const char* name)
{
    if (!strcmp(name, "TEST_NATIVE_JOB")) return individual;
    assert(!strcmp(name, "PS3RECOMP_XRD_OPTIMIZE"));
    return profile;
}
static int verify(const spu_native_job_invocation* job)
{
    ++verifies;
    return job->image_size == sizeof(image) &&
        !memcmp(job->image, image, sizeof(image));
}
static int can_execute(const spu_native_job_invocation* job)
{
    ++preflights;
    return job->descriptor_size == sizeof(descriptor) &&
        job->descriptor[0] == descriptor[0];
}
static int execute(const spu_native_job_invocation* job)
{
    assert(job->job_ea == 0x1000);
    ++executions;
    return failure ? -1 : 0;
}
static enum spu_native_job_result dispatch(const spu_native_job_replacement* table,
    size_t n, const spu_native_job_invocation* job, int compiled)
{
    enum spu_native_job_result rc = spu_native_job_try(table, n, job, lookup, compiled);
    if (rc == SPU_NATIVE_JOB_DECLINED) ++lifted;
    return rc;
}
static void clear(void) { verifies = preflights = executions = lifted = failure = 0; }
int main(void)
{
    spu_native_job_replacement e = {0x1234, sizeof(image), "TEST_NATIVE_JOB", 1,
        verify, can_execute, execute};
    spu_native_job_invocation j = {0x1234, image, sizeof(image), 0x1000,
        descriptor, sizeof(descriptor), 999};
    const char* values[] = {NULL, "0", "1", "", "invalid"};
    unsigned cases = 0;
    for (size_t a = 0; a < 5; ++a) for (size_t b = 0; b < 5; ++b)
        for (int compiled = 0; compiled <= 1; ++compiled)
            for (int eligible = 0; eligible <= 1; ++eligible) {
                clear(); individual = values[a]; profile = values[b]; e.profile_default = eligible;
                int expected = individual ? !strcmp(individual, "1") :
                    eligible && (profile ? !strcmp(profile, "1") : compiled);
                assert(dispatch(&e, 1, &j, compiled) ==
                    (expected ? SPU_NATIVE_JOB_COMPLETED : SPU_NATIVE_JOB_DECLINED));
                assert(verifies == expected && preflights == expected && executions == expected);
                assert(lifted == !expected);
                ++cases;
            }
    individual = "1"; profile = "1"; e.profile_default = 1;
    clear(); assert(dispatch(spu_xrd_native_jobs, SPU_XRD_NATIVE_JOB_COUNT, &j, 1) == 0);
    assert(lifted == 1 && !verifies && !executions);
    clear(); j.fingerprint++;
    assert(dispatch(&e, 1, &j, 1) == 0 && lifted == 1 && !verifies); j.fingerprint--;
    clear(); j.image_size--;
    assert(dispatch(&e, 1, &j, 1) == 0 && lifted == 1 && !verifies); j.image_size++;
    clear(); j.image = wrong_image;
    assert(dispatch(&e, 1, &j, 1) == 0 && lifted == 1 && verifies == 1 && !preflights && !executions);
    j.image = image;
    clear(); j.descriptor = wrong_descriptor;
    assert(dispatch(&e, 1, &j, 1) == 0 && lifted == 1 && preflights == 1 && !executions);
    j.descriptor = descriptor;
    clear(); j.descriptor = NULL;
    assert(dispatch(&e, 1, &j, 1) == 0 && lifted == 1 && !verifies); j.descriptor = descriptor;
    clear(); spu_native_job_replacement dup[] = {e, e};
    assert(dispatch(dup, 2, &j, 1) == 0 && lifted == 1 && !verifies);
    clear(); spu_native_job_replacement bad = e; bad.verify_image = NULL;
    assert(dispatch(&bad, 1, &j, 1) == 0 && lifted == 1 && !verifies);
    clear(); failure = 1;
    assert(dispatch(&e, 1, &j, 1) == SPU_NATIVE_JOB_FAILED && executions == 1 && !lifted);
    clear(); assert(dispatch(&e, 1, &j, 1) == SPU_NATIVE_JOB_COMPLETED && executions == 1 && !lifted);
    printf("%u profile/override cases and 9 dispatch guards passed\n", cases);
    return 0;
}
