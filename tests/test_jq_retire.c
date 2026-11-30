#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t size, refs, slot; } JqImage;
typedef struct JqTask { struct JqTask* next; JqImage* image; } JqTask;
#define JQ_ALLOC_PER_CLASS 2u
static JqImage* s_jq_images[64];
static JqTask* s_alloc_free[12];
static unsigned s_alloc_count[12];
#include "../libs/spurs/jq_image_directory.h"
#include "../libs/spurs/jq_task_retire.h"

static void reset(void)
{
    memset(s_jq_images, 0, sizeof(s_jq_images));
    memset(s_alloc_free, 0, sizeof(s_alloc_free));
    memset(s_alloc_count, 0, sizeof(s_alloc_count));
}

int main(void)
{
    JqImage a = {64, 2, 0}, b = {64, 1, 0};
    JqTask x = {NULL, &a}, y = {NULL, &a}, z = {NULL, &b};
    s_jq_images[0] = &a;
    assert(jq_retire_locked(&x, 11, 1, 1, 0) == JQ_RETIRE_RECYCLED);
    assert(a.refs == 1 && s_jq_images[0] == &a && s_alloc_free[11] == &x);
    assert(jq_retire_locked(&y, 11, 1, 1, 0) == JQ_RETIRE_RECYCLED);
    assert(!a.refs && s_jq_images[0] == &a && s_alloc_free[11] == &y && y.next == &x);
    assert(s_alloc_count[11] == 2);
    assert(jq_directory_publish(s_jq_images, &b, 0) == &a);
    /* At the allocation limit, drop the reference but do not retain a task. */
    assert(jq_retire_locked(&z, 11, 1, 0, 0) == JQ_RETIRE_FREE_IMAGE);
    assert(!s_jq_images[0] && !b.refs && s_alloc_count[11] == 2);

    reset(); a.refs = b.refs = 1; s_jq_images[0] = &a;
    assert(!jq_directory_publish(s_jq_images, &b, 0)); /* live old image detached */
    assert(jq_retire_locked(&x, 11, 1, 1, 0) == (JQ_RETIRE_FREE_IMAGE | JQ_RETIRE_RECYCLED));
    assert(!a.refs && s_jq_images[0] == &b && b.refs == 1);
    assert(jq_retire_locked(&z, 11, 1, 1, 1) == JQ_RETIRE_FREE_IMAGE);
    assert(!s_jq_images[0] && s_alloc_count[11] == 1); /* shutdown retains nothing new */

    reset(); a.refs = 1; a.size = 65537; s_jq_images[0] = &a;
    assert(jq_retire_locked(&x, 11, 0, 1, 0) == JQ_RETIRE_FREE_IMAGE);
    assert(!s_jq_images[0] && !s_alloc_count[11]); /* too large to retain */
    reset(); a.refs = 1; a.size = 64; s_jq_images[0] = &a;
    assert(jq_retire_locked(&x, 11, 0, 1, 0) == 0);
    assert(!a.refs && s_jq_images[0] == &a && !s_alloc_count[11]);
    x.image = NULL;
    assert(jq_retire_locked(&x, 4, 1, 0, 0) == JQ_RETIRE_RECYCLED);
    assert(s_alloc_free[4] == &x && s_alloc_count[4] == 1 && !s_alloc_count[11]);
    y.image = NULL;
    assert(jq_retire_locked(&y, 4, 0, 0, 0) == 0);
    assert(s_alloc_count[4] == 1);
    puts("JQ retirement: shared references, idle retention, eviction, full classes and shutdown passed");
    return 0;
}
