#include <pthread.h>
#include <stdlib.h>

#define ARENA_IMPL__
#include "Arena.h"

#include "unit_test/unit_test_assert.h"

void test_alloc_mul_thr_121(void);
void test_free_one_thr();

int main(void)
{
    test_alloc_mul_thr_121();
    test_free_one_thr();
    exit(EXIT_SUCCESS);
}

void *test_alloc_121_routine(void *unused)
{
    (void)unused;
    const int OBJ_NUM = 5;

    WITH_ARENA
    {
        for (int i = 0; i < OBJ_NUM; i++) {
            ASSERT(arena_alloc(ARN_BLOCK_CAP) != NULL, "allocation failed");
        }
    }

    ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;
    pthread_mutex_lock(&seg->header.allock);
    int allocated = 0;
    for (size_t i = ARN_MAXIMUM_THD_NUM; i < ARN_NORMAL_HEAP_BLOCK_NUM; i++) {
        if (seg->header.owners[i] == ARN_TID) {
            allocated++;
        }
    }
    pthread_mutex_unlock(&seg->header.allock);

    ASSERT(allocated == OBJ_NUM - 1, "121 failed (allocated %d: expected %d)",
           allocated, OBJ_NUM);

    return NULL;
}

void test_alloc_mul_thr_121(void)
{
    const int TEST_THR_NUM = 4;
    pthread_t threads[TEST_THR_NUM];

    for (int i = 0; i < TEST_THR_NUM; i++) {
        pthread_create(&threads[i], NULL, test_alloc_121_routine, NULL);
    }

    for (int i = 0; i < TEST_THR_NUM; i++) {
        pthread_join(threads[i], NULL);
    }
}

void *test_free_one_thr_routine(void *)
{
    ArenaBlock *blk;

    WITH_ARENA
    {
        arena_alloc(0);

        ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;
        blk = &seg->blocks[ARN_TID];
        ASSERT(blk->header.occu_flags[0], "allocation failure");
    }

    ASSERT(!blk->header.occu_flags[0], "allocation failure");

    return NULL;
}

void test_free_one_thr(void)
{
    pthread_t thr;

    pthread_create(&thr, NULL, test_free_one_thr_routine, NULL);

    pthread_join(thr, NULL);
}
