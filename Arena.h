#ifndef ARENA_H__
#define ARENA_H__

#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <unistd.h>

#define ARN_ERRNO int
#define ARN_TRAP(evar, eval)                                                   \
    do {                                                                       \
        evar = (eval);                                                         \
        goto eocf;                                                             \
    } while (0)

typedef atomic_uint_fast8_t arena_atomic_bitmap_t;
typedef uint_fast8_t arena_bitmap_t;
#define ARN_ATOMIC_BITMAP_SZ_IN_BYTE (sizeof(arena_atomic_bitmap_t))
#define ARN_ATOMIC_BITMAP_SZ_IN_BIT ((sizeof(arena_atomic_bitmap_t)) << 3)

// ==== ARNEA POINTER ====

#define ARN_POINTER_SZ 16 // (Bytes)
typedef struct
{
    void *addr;
    // bit map: high [ 7 6 5 4 3 2 1 0 ] low
    // 0: escaped from current stack frame
    // 1: escaped from current stack
    // 7: escaped from current thread
    // others: reserved
    uint64_t escape_flags : 8;
    uint64_t size : 56;
} ArenaPointer;

#define ARN_WRAP_POINTER(raw, sz)                                              \
    ((ArenaPointer){                                                           \
        .addr = (void *)(raw),                                                 \
        .escape_flags = 0,                                                     \
        .size = sz,                                                            \
    })

#define ARN_UNWRAP_POINTER(wrapped, raw, sz)                                   \
    do {                                                                       \
        ArenaPointer ap = (wrapped);                                           \
        raw = ap.addr;                                                         \
        sz = ap.size;                                                          \
    } while (0)

typedef enum {
    ARN_ESC_FRM = ((uint64_t)(1 << 0)),
    ARN_ESC_STK = ((uint64_t)(1 << 1)),
    ARN_ESC_THD = ((uint64_t)(1 << 7)),
} ArenaEscapeFlag;

#define ARN_FLIP_ESCAPE_FLAGS(wrapped, flags)                                  \
    do {                                                                       \
        ArenaPointer *pwrapped = &(wrapped);                                   \
        uint64_t mask = (flags);                                               \
        pwrapped->escape_flags ^= mask;                                        \
    } while (0)

/* Check if all flags specified are set. */
static inline bool arena_escaped(ArenaPointer *wrapped, uint64_t flags);

// ==== ARNEA POINTER ====

// ==== ARENA LAYOUT ====

static inline ARN_ERRNO arena_name_memory_space(void *start, size_t length,
                                                const char *name);

#define ARN_MEMORY_SPACE_NAME_CAP 80
#define ARN_NAME_MEMORY_SPACE(start, length, arena_errno, format, ...)         \
    do {                                                                       \
        char name[ARN_MEMORY_SPACE_NAME_CAP];                                  \
        snprintf(name, ARN_MEMORY_SPACE_NAME_CAP,                              \
                 format __VA_OPT__(, ) __VA_ARGS__);                           \
        arena_errno = arena_name_memory_space(start, length, name);            \
    } while (0)

#define ARN_MAXIMUM_THD_NUM                                                    \
    (((size_t)1 << 12) -                                                       \
     1) // 4K - 1 (maximum number of arena threads, tid 0 reserved)

#define ARN_MEMORY_SZ ((size_t)1 << 38) // 256G (Bytes)

#define ARN_STK_SZ ((size_t)1 << 34) // 16G (Bytes)

// Space for each thread to hold its arena pointer related data.
#define ARN_THD_STK_SZ (ARN_STK_SZ / (ARN_MAXIMUM_THD_NUM + 1)) // 4M (Bytes)

#define ARN_THD_STK_HEADER_SZ ((size_t)64) // (Bytes)

#define ARN_THD_STK_CAP (ARN_THD_STK_SZ - ARN_THD_STK_HEADER_SZ)

// Space for each thread to hold its thread pointers.
#define ARN_THD_STK_MAXIMUM_THD_POINTER_SZ (ARN_THD_STK_CAP >> 2)
#define ARN_THD_STK_MAXIMUM_THD_POINTER_NUM                                    \
    (ARN_THD_STK_MAXIMUM_THD_POINTER_SZ / ARN_POINTER_SZ)

// Space for each thread to hold its local pointers.
#define ARN_THD_STK_MAXIMUM_LOC_POINTER_SZ                                     \
    (ARN_THD_STK_CAP - ARN_THD_STK_MAXIMUM_THD_POINTER_SZ)
#define ARN_THD_STK_MAXIMUM_LOC_POINTER_NUM                                    \
    (ARN_THD_STK_MAXIMUM_LOC_POINTER_SZ / ARN_POINTER_SZ)

#define ARN_BLOCK_SZ ((size_t)1 << 19) // 512K (Bytes)
#define ARN_BLOCK_HEADER_SZ (ARN_BLOCK_SZ >> 7)
#define ARN_BLOCK_CAP (ARN_BLOCK_SZ - ARN_BLOCK_HEADER_SZ)

#define ARN_NORMAL_HEAP_ADDR ((void *)((size_t)arena_memory + ARN_STK_SZ))

#define ARN_NORMAL_HEAP_SZ ((size_t)1 << 36) // 64G (Bytes)
#define ARN_NORMAL_HEAP_HEADER_SZ (ARN_BLOCK_SZ << 1)
#define ARN_NORMAL_HEAP_CAP (ARN_NORMAL_HEAP_SZ - ARN_NORMAL_HEAP_HEADER_SZ)

extern void *arena_memory;

static inline void arena_format_memory(void);

#define ARN_LOCATE_STK(tid)                                                    \
    ((0 < tid && tid < (int)ARN_MAXIMUM_THD_NUM + 1)                           \
         ? &((ArenaStack *)arena_memory)[tid]                                  \
         : NULL)

typedef uint8_t ArenaDataUnit[alignof(max_align_t)];
#define ARN_DATA_UNIT_SZ (alignof(max_align_t))

#define ARN_BLOCK_DATA_UNIT_NUM (ARN_BLOCK_CAP / ARN_DATA_UNIT_SZ)

typedef struct
{
    arena_bitmap_t occu_flags[ARN_BLOCK_DATA_UNIT_NUM >> 3];
    size_t next;
} ArenaBlockHeader;

typedef struct
{
    ArenaBlockHeader header;
    uint8_t reserved[ARN_BLOCK_HEADER_SZ - sizeof(ArenaBlockHeader)];
    ArenaDataUnit data[ARN_BLOCK_DATA_UNIT_NUM];
} ArenaBlock;

#define ARN_HUGE_HEAP_ADDR                                                     \
    ((void *)((size_t)ARN_NORMAL_HEAP_ADDR + ARN_NORMAL_HEAP_SZ))

#define ARN_HUGE_HEAP_SZ ((size_t)1 << 36) // 64G (Bytes)
#define ARN_HUGE_HEAP_HEADER_SZ (ARN_BLOCK_SZ)
#define ARN_HUGE_HEAP_CAP (ARN_HUGE_HEAP_SZ - ARN_HUGE_HEAP_HEADER_SZ)
#define ARN_HUGE_HEAP_BLOCK_NUM (ARN_HUGE_HEAP_CAP / ARN_BLOCK_SZ)

#define ARN_HUGE_OBJ_HEADER_SZ ((size_t)1 << 5) // 32 (Bytes)

// ==== ARENA LAYOUT ====

// ==== ARENA THREADS ====

#define ARN_TID_BITMAP_NUM                                                     \
    ((ARN_MAXIMUM_THD_NUM + 1) / ARN_ATOMIC_BITMAP_SZ_IN_BIT)

// A 1 at index 0, others are 0s.
extern arena_atomic_bitmap_t arena_tids[ARN_TID_BITMAP_NUM + 1];

/* Find an available thread id, if it does not exist, return -1. */
static inline int arena_next_tid(void);
/* Free an occupied thread id, ignore illegal specify. */
static inline void arena_free_tid(int tid);

extern pthread_once_t arena_thread_once;
extern pthread_key_t arena_thread_key;

/* Call arena to manage heap memory allocated in this posix threas, return -1
 * when initialization failed, stack frame on success.  */
static inline int arena_thread_init(void);

// ==== ARNEA THREADS ====

// ==== ARENA STACK ====

typedef struct
{
    size_t lp_offset;
    size_t tp_offset;
    int tid;
} ArenaStackHeader;

typedef struct
{
    ArenaStackHeader header;
    uint8_t reserved[ARN_THD_STK_HEADER_SZ - sizeof(ArenaStackHeader)];
    ArenaPointer local_pointers[ARN_THD_STK_MAXIMUM_LOC_POINTER_NUM];
    ArenaPointer thread_pointers[ARN_THD_STK_MAXIMUM_THD_POINTER_NUM];
} ArenaStack;

extern _Thread_local ArenaStack *p_arena_stack;

#define ARN_LP_OFFSET (p_arena_stack->header.lp_offset)
#define ARN_TP_OFFSET (p_arena_stack->header.tp_offset)
#define ARN_TID (p_arena_stack->header.tid)

#define ARN_LOC_POINTER(pos) (p_arena_stack->local_pointers[pos])
#define ARN_THR_POINTER(pos) (p_arena_stack->thread_pointers[pos])

#define ARN_STK_RESV (&p_arena_stack->local_pointers[ARN_LP_OFFSET++])

static inline void arena_format_stack(void);

static inline size_t arena_create_stack_frame(void);
static inline void arena_delete_stack_frame(size_t frame);

/* Register a raw pointer to stack of current thread, return EOVERFLOW when
 * stack is already full. */
static inline ARN_ERRNO arena_stack_accept(void *ptr, size_t size);

/* Find a registered pointer by raw pointer that is visiable for specified stack
 * frame, return NULL when pointer not found. */
static inline ArenaPointer *arena_stack_find(void *ptr, size_t frame);

// ==== ARENA STACK ====

// ==== ARENA HEAP NORMAL ====

#define ARN_NORMAL_HEAP_BLOCK_NUM (ARN_NORMAL_HEAP_CAP / ARN_BLOCK_SZ)

typedef struct
{
    int16_t owners[ARN_NORMAL_HEAP_BLOCK_NUM]; // arena thread ids
    pthread_mutex_t allock;
} ArenaNormalHeapHeader;

typedef struct
{
    ArenaNormalHeapHeader header;
    uint8_t reserved[ARN_NORMAL_HEAP_HEADER_SZ - sizeof(ArenaNormalHeapHeader)];
    ArenaBlock blocks[ARN_NORMAL_HEAP_BLOCK_NUM];
} ArenaNormalHeap;

static inline void arena_format_normal_heap(void);

/* Allocate one more block to specified thread, return 0/ENOMEM when success/no
 * block left respectively. */
static inline ARN_ERRNO arena_alloc_normal_block(int tid, size_t *pbid);

static inline void *arena_alloc_normal_object(int tid, size_t size);
/* Try to allocate unit_num of data units in specified block. */
static inline void *arena_block_try_alloc(ArenaBlock *blk, size_t unit_num);

static inline void arena_free_normal_object(void *obj, size_t size);
static inline bool arena_is_object_normal(void *obj);
/* To which block specified blongs, return 0 when object is not normal. */
static inline size_t arena_object_belongs2(void *obj);

/* Free all blocks allocated to the thread. */
static inline void arena_free_normal_blocks(int tid);

// ==== ARENA HEAP NORMAL ====

// ==== ARENA HEAP HUGE ====

typedef struct
{
    void *prev;    // address of previous huge object's header
    void *next;    // address of next huge object's header
    void *brother; // header of current thread's previous huge object
    uint64_t valid : 8;
    uint64_t cap : 56;
} ArenaHugeObjectHeader;

typedef struct
{
    pthread_mutex_t allock;
    ArenaHugeObjectHeader *first;
    ArenaHugeObjectHeader *last;
    ArenaHugeObjectHeader *lasts[ARN_MAXIMUM_THD_NUM + 1];
} ArenaHugeHeapHeader;

typedef struct
{
    ArenaHugeHeapHeader header;
    uint8_t reserved[ARN_HUGE_HEAP_HEADER_SZ - sizeof(ArenaHugeHeapHeader)];
    uint8_t data[ARN_BLOCK_SZ * ARN_HUGE_HEAP_BLOCK_NUM];
} ArenaHugeHeap;

static inline void arena_format_huge_heap(void);

static inline void *arena_alloc_huge_obj(int tid, size_t size);
static inline void arena_free_huge_obj(int tid, void *ptr);

// ==== ARENA HEAP HUGE ====

void *arena_alloc(size_t size);
void arena_free(ArenaPointer ptr);

// ==== IMPLEMENTATION ====

static inline bool arena_escaped(ArenaPointer *wrapped, uint64_t flags)
{
    return !((wrapped->escape_flags & flags) ^ flags);
}

static inline ARN_ERRNO arena_name_memory_space(void *start, size_t length,
                                                const char *name)
{
    assert(start);

    size_t pgsz = sysconf(_SC_PAGESIZE);
    if (length % pgsz != 0) {
        return EPERM;
    }

    return prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, (unsigned long)start,
                 (unsigned long)length, name) >= 0
               ? 0
               : errno;
}

static inline int arena_next_tid(void)
{
    const size_t MAXIMUM_TRY_TIMES = 3;

    for (size_t times_tried = 0; times_tried < MAXIMUM_TRY_TIMES;
         times_tried++) {
        for (int bi = 0; (size_t)bi < ARN_ATOMIC_BITMAP_SZ_IN_BIT; bi++) {
            for (int wi = 0; (size_t)wi < ARN_TID_BITMAP_NUM; wi++) {
                arena_bitmap_t bm = atomic_load(&arena_tids[wi]);
                assert(wi | bi | bm);

                while (!(bm & ((arena_bitmap_t)1 << bi))) {
                    if (atomic_compare_exchange_weak_explicit(
                            &arena_tids[wi], &bm,
                            bm | ((arena_bitmap_t)1 << bi),
                            memory_order_acq_rel, memory_order_acquire)) {
                        return wi * (int)ARN_ATOMIC_BITMAP_SZ_IN_BIT + bi;
                    }
                }
            }
        }
    }

    return -1;
}

static inline void arena_free_tid(int tid)
{
    if (tid <= 0 || ARN_MAXIMUM_THD_NUM <= (size_t)tid)
        return;

    int wi = tid / ARN_ATOMIC_BITMAP_SZ_IN_BIT,
        bi = tid % ARN_ATOMIC_BITMAP_SZ_IN_BIT;

    atomic_fetch_and(&arena_tids[wi], ~((arena_bitmap_t)1 << bi));
}

static inline ARN_ERRNO arena_stack_accept(void *ptr, size_t size)
{
    if (ARN_LP_OFFSET >= ARN_THD_STK_MAXIMUM_LOC_POINTER_NUM)
        return EOVERFLOW;

    ArenaPointer *wrapped = ARN_STK_RESV;

    wrapped->addr = ptr;
    wrapped->size = size;
    wrapped->escape_flags = 0;

    return 0;
}

static inline ArenaPointer *arena_stack_find(void *ptr, size_t frame)
{
    for (size_t pos = frame; pos < ARN_LP_OFFSET; pos++)
        if (ARN_LOC_POINTER(pos).addr == ptr)
            return &ARN_LOC_POINTER(pos);

    for (size_t pos = 0; pos < ARN_TP_OFFSET; pos++)
        if (ARN_THR_POINTER(pos).addr == ptr)
            return &ARN_LOC_POINTER(pos);

    return NULL;
}

static inline void arena_format_memory(void)
{
    arena_memory = mmap(NULL, ARN_MEMORY_SZ, PROT_READ | PROT_WRITE,
                        MAP_ANON | MAP_PRIVATE | MAP_NORESERVE, -1, 0);
    if (arena_memory == MAP_FAILED)
        abort(); // the program cannot run at all

    arena_format_stack();
    arena_format_normal_heap();
    arena_format_huge_heap();
}

static inline void arena_format_stack(void)
{
    static_assert(ARN_STK_SZ == sizeof(ArenaStack) * (ARN_MAXIMUM_THD_NUM + 1),
                  "bad aligned stack");
    size_t start = (size_t)arena_memory;

    int e = 0;
    for (size_t i = 0; i < ARN_MAXIMUM_THD_NUM; i++) {
        ARN_NAME_MEMORY_SPACE((void *)(start + i * ARN_THD_STK_SZ),
                              ARN_THD_STK_SZ, e, "__arena_thr%zu_stk__", i);
        if (e)
            abort(); // the program cannot run at all
    }
}

static inline void arena_format_huge_heap(void)
{
    static_assert(ARN_HUGE_HEAP_SZ == sizeof(ArenaHugeHeap),
                  "bad aligned huge heap");
    static_assert(ARN_HUGE_OBJ_HEADER_SZ == sizeof(ArenaHugeObjectHeader),
                  "bad aligned huge object header");
    size_t start = (size_t)arena_memory + ARN_STK_SZ + ARN_NORMAL_HEAP_SZ;

    int e = 0;
    ARN_NAME_MEMORY_SPACE((void *)start, ARN_HUGE_HEAP_SZ, e,
                          "__arena_heap_unused__");
    ARN_NAME_MEMORY_SPACE((void *)start, ARN_HUGE_HEAP_HEADER_SZ, e,
                          "__arena_huge_heap_header__");
    (void)e;

    ArenaHugeHeapHeader *h = (void *)start;

    pthread_mutex_init(&h->allock, NULL);
}

static inline void arena_set_huge_obj_header(ArenaHugeObjectHeader *header,
                                             void *brother, size_t cap,
                                             void *prev, void *next)
{
    header->brother = brother;
    header->cap = cap;
    header->prev = prev;
    header->next = next;
    header->valid = 1;
}

static inline size_t arena_calculate_huge_obj_actual_size(size_t size)
{
    size_t wrapped_size = size + ARN_HUGE_OBJ_HEADER_SZ;
    size_t blocks_needed = wrapped_size / ARN_BLOCK_SZ;
    blocks_needed += wrapped_size % ARN_BLOCK_SZ ? 1 : 0;

    // allocate more memory to avoid reallocate frequently
    if (blocks_needed <= ((size_t)1 << 22) / ARN_BLOCK_SZ) {
        blocks_needed <<= 1;
    } else if (blocks_needed <= ((size_t)1 << 32) / ARN_BLOCK_SZ) {
        blocks_needed += blocks_needed >> 1;
    }

    return blocks_needed * ARN_BLOCK_SZ;
}

#define ARN_BROTHER_HUGE_OBJ(obj) (((ArenaHugeObjectHeader *)obj)->brother)

static inline void *arena_alloc_huge_obj(int tid, size_t size)
{
    size = arena_calculate_huge_obj_actual_size(size);
    if (size > ARN_HUGE_HEAP_CAP) {
        return NULL;
    }

    ArenaHugeHeap *seg = ARN_HUGE_HEAP_ADDR;
    void *ptr = NULL;
    size_t heap_beg = (size_t)seg->data,
           heap_end = heap_beg + ARN_HUGE_HEAP_CAP;

    pthread_mutex_lock(&seg->header.allock);

    size_t beg = heap_beg, end = beg + size;
    ArenaHugeObjectHeader *blk = seg->header.first;
    while (end <= heap_end) {
        if (!blk || (size_t)blk >= end) {
            break;
        }

        if (!blk->valid || (size_t)blk + blk->cap < beg) {
            blk = blk->next;
            continue;
        }

        beg = (size_t)blk + blk->cap;
        end = beg + size;
        blk = blk->next;
    }

    if (end > heap_end) {
        ARN_TRAP(ptr, NULL);
    }

    memset((void *)beg, 0, ARN_HUGE_OBJ_HEADER_SZ);

    for (blk = seg->header.first; blk != NULL; blk = blk->next) {
        if ((size_t)blk < beg) {
            if ((size_t)blk + blk->cap > beg) {
                blk->cap = beg - (size_t)blk;
            }
            if ((size_t)blk + blk->cap > end) {
                ArenaHugeObjectHeader *neo = (void *)end;
                neo->cap = (size_t)blk + blk->cap - end;
                neo->prev = blk;
                neo->next = blk->next;
                if (blk->next)
                    ((ArenaHugeObjectHeader *)blk->next)->prev = neo;
                blk->next = neo;
                neo->valid = 0;
            }
            continue;
        } else if ((size_t)blk < end) {
            if ((size_t)blk + blk->cap <= end) {
                ArenaHugeObjectHeader *prev = blk->prev;
                ArenaHugeObjectHeader *next = blk->next;
                if (prev)
                    prev->next = next;
                if (next)
                    next->prev = prev;
                if (seg->header.first == blk) {
                    seg->header.first = next;
                }
                if (seg->header.last == blk) {
                    seg->header.last = prev;
                }
            } else {
                ArenaHugeObjectHeader *neo = (void *)end;
                ArenaHugeObjectHeader *prev = blk->prev;
                ArenaHugeObjectHeader *next = blk->next;
                if (prev)
                    prev->next = neo;
                if (next)
                    next->prev = neo;
                if (seg->header.first == blk) {
                    seg->header.first = neo;
                }
                if (seg->header.last == blk) {
                    seg->header.last = neo;
                }
                blk->cap -= end - (size_t)blk;
                memcpy(neo, blk, ARN_HUGE_OBJ_HEADER_SZ);
            }
            continue;
        }
        break;
    }

    ArenaHugeObjectHeader *prev = seg->header.first, *next = seg->header.last;
    if (prev == NULL) {
        seg->header.first = (void *)beg;
        seg->header.last = (void *)beg;
        ARN_TRAP(ptr, (void *)(beg + ARN_HUGE_OBJ_HEADER_SZ));
    }
    if (beg < (size_t)prev) {
        seg->header.first = (void *)beg;
        prev->prev = (void *)beg;
        ((ArenaHugeObjectHeader *)beg)->next = prev;
        ARN_TRAP(ptr, (void *)(beg + ARN_HUGE_OBJ_HEADER_SZ));
    }
    if (beg > (size_t)next) {
        seg->header.last = (void *)beg;
        next->next = (void *)beg;
        ((ArenaHugeObjectHeader *)beg)->prev = next;
        ARN_TRAP(ptr, (void *)(beg + ARN_HUGE_OBJ_HEADER_SZ));
    }
    while ((size_t)prev < beg) {
        prev = prev->next;
    }
    prev = prev->prev;
    while ((size_t)next >= end) {
        next = next->prev;
    }
    next = next->next;

    prev->next = (void *)beg;
    next->prev = (void *)beg;
    ((ArenaHugeObjectHeader *)beg)->prev = prev;
    ((ArenaHugeObjectHeader *)beg)->next = next;

    ptr = (void *)(beg + ARN_HUGE_OBJ_HEADER_SZ);

eocf:
    if (ptr) {
        blk = (void *)((size_t)ptr - ARN_HUGE_OBJ_HEADER_SZ);
        blk->valid = 1;
        blk->brother = seg->header.lasts[tid];
        blk->cap = size;
        seg->header.lasts[tid] = blk;
    }
    pthread_mutex_unlock(&seg->header.allock);

    return ptr;
}

static inline void arena_free_huge_obj(int tid, void *ptr)
{
    ArenaHugeHeap *seg = ARN_HUGE_HEAP_ADDR;

    ArenaHugeObjectHeader *target =
        (void *)((size_t)ptr - ARN_HUGE_OBJ_HEADER_SZ);
    ArenaHugeObjectHeader *younger = seg->header.lasts[tid];

    if (younger == target) {
        seg->header.lasts[tid] = younger->brother;
        goto eocf;
    }

    while (younger && target != ARN_BROTHER_HUGE_OBJ(younger)) {
        younger = ARN_BROTHER_HUGE_OBJ(younger);
    }
    if (!younger)
        return;

    younger->brother = target->brother;

eocf:
    pthread_mutex_lock(&seg->header.allock);
    target->valid = 0;
    pthread_mutex_unlock(&seg->header.allock);
}

static inline void arena_thread_on_exit(void *unused)
{
    (void)unused;

    int tid = ARN_TID;

    // TODO: free thread pointers
    arena_free_normal_blocks(ARN_TID);

    madvise(ARN_LOCATE_STK(ARN_TID), ARN_THD_STK_SZ, MADV_DONTNEED);
    p_arena_stack = NULL;

    arena_free_tid(tid);
}

static inline void arena_init_thread_once(void)
{
    arena_format_memory();
    pthread_key_create(&arena_thread_key, arena_thread_on_exit);
}

static inline int arena_thread_init(void)
{
    if (!p_arena_stack) {
        pthread_once(&arena_thread_once, arena_init_thread_once);

        int tid = arena_next_tid();
        if (tid < 0)
            return -1;

        p_arena_stack = ARN_LOCATE_STK(tid);
        ARN_TID = tid;
        ARN_LP_OFFSET = 0;
        ARN_TP_OFFSET = 0;

        if (pthread_setspecific(arena_thread_key, p_arena_stack) != 0) {
            p_arena_stack = NULL;
            return -1;
        }
    }

    return ARN_LP_OFFSET;
}

static inline size_t arena_create_stack_frame(void) { return ARN_LP_OFFSET; }

static inline void arena_delete_stack_frame(size_t frame)
{
    if (frame >= ARN_THD_STK_MAXIMUM_LOC_POINTER_NUM)
        return;

    size_t prev_frame_end = frame;

    while (frame < ARN_THD_STK_MAXIMUM_LOC_POINTER_NUM) {
        ArenaPointer ptr = ARN_LOC_POINTER(frame);
        ;

        if (ptr.escape_flags & ARN_ESC_FRM) {
            ARN_LOC_POINTER(prev_frame_end++) = ptr;
            ARN_FLIP_ESCAPE_FLAGS(ARN_LOC_POINTER(prev_frame_end - 1),
                                  ARN_ESC_FRM);
        } else {
            arena_free(ptr);
        }

        frame++;
    }

    ARN_LP_OFFSET = prev_frame_end;
}

static inline void arena_format_normal_heap(void)
{
    ARN_ERRNO e;
    static_assert(ARN_BLOCK_SZ == sizeof(ArenaBlock), "unexpected block size");
    static_assert(ARN_NORMAL_HEAP_SZ == sizeof(ArenaNormalHeap),
                  "unexpected normal heap size");

    ArenaNormalHeap *normal = ARN_NORMAL_HEAP_ADDR;
    ARN_NAME_MEMORY_SPACE(normal, ARN_NORMAL_HEAP_SZ, e,
                          "__arena_heap_unused__");
    ARN_NAME_MEMORY_SPACE(normal, ARN_NORMAL_HEAP_HEADER_SZ, e,
                          "__arena_normal_heap_header__");

    size_t blk = (size_t)normal + ARN_NORMAL_HEAP_HEADER_SZ;

    for (size_t i = 0; i < ARN_MAXIMUM_THD_NUM; i++) {
        ARN_NAME_MEMORY_SPACE((void *)blk, ARN_BLOCK_SZ, e,
                              "__arena_heap_thr%zu_using__", i);
    }

    (void)e;

    ArenaNormalHeapHeader *h = ARN_NORMAL_HEAP_ADDR;
    pthread_mutex_init(&h->allock, NULL);
}

static inline ARN_ERRNO arena_alloc_normal_block(int tid, size_t *pbid)
{
    ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;
    pthread_mutex_lock(&seg->header.allock);
    int arena_errno;

    for (size_t bid = ARN_MAXIMUM_THD_NUM; bid < ARN_NORMAL_HEAP_BLOCK_NUM;
         bid++) {
        if (!seg->header.owners[bid]) {
            seg->header.owners[bid] = tid;
            *pbid = bid;
            ARN_TRAP(arena_errno, 0);
        }
    }
    ARN_TRAP(arena_errno, ENOMEM);

eocf:
    pthread_mutex_unlock(&seg->header.allock);
    return arena_errno;
}

static inline void *arena_alloc_normal_object(int tid, size_t size)
{
    if (size > ARN_BLOCK_CAP) {
        return NULL;
    }

    ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;

    size_t bid = tid;
    ArenaBlock *blk = &seg->blocks[bid];

    size_t units_needed = (size + ARN_DATA_UNIT_SZ - 1) / ARN_DATA_UNIT_SZ;
    units_needed += units_needed ? 0 : 1;

    void *addr = NULL;
    while (!(addr = arena_block_try_alloc(blk, units_needed))) {
        if (!(bid = blk->header.next)) {
            break;
        }
        blk = &seg->blocks[bid];
    }
    if (addr)
        return addr;

    if (arena_alloc_normal_block(tid, &bid) == ENOMEM) {
        return NULL;
    }

    blk->header.next = bid;
    return arena_block_try_alloc(&seg->blocks[bid], units_needed);
}

static inline void *arena_block_try_alloc(ArenaBlock *blk, size_t unit_num)
{
    size_t beg, end;
    for (beg = 0; beg <= ARN_BLOCK_DATA_UNIT_NUM - unit_num; beg++) {
        for (end = beg; end < ARN_BLOCK_DATA_UNIT_NUM; end++) {
            arena_bitmap_t bm = blk->header.occu_flags[end >> 3];
            arena_bitmap_t f = bm & ((arena_bitmap_t)1 << (end & 7));
            if (f) {
                beg = end;
                break;
            }
            if (end - beg + 1 >= unit_num) {
                end++;
                break;
            }
        }
        if (end - beg >= unit_num)
            break;
    }
    if (end <= beg || end - beg < unit_num)
        return NULL;

    void *addr = &blk->data[beg];

    while (beg < end) {
        arena_bitmap_t *bm = &blk->header.occu_flags[beg >> 3];
        arena_bitmap_t mask = (arena_bitmap_t)1 << (beg & 7);
        *bm |= mask;
        beg++;
    }

    return addr;
}

static inline void arena_free_normal_object(void *obj, size_t size)
{
    ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;
    size_t bid;

    if (!(bid = arena_object_belongs2(obj))) {
        return;
    }

    ArenaBlock *blk = &seg->blocks[bid];

    size_t start = ((size_t)obj - (size_t)blk->data) / ARN_DATA_UNIT_SZ;

    size_t units_needed = (size + ARN_DATA_UNIT_SZ - 1) / ARN_DATA_UNIT_SZ;
    units_needed += units_needed ? 0 : 1;

    for (size_t i = start; i < start + units_needed; i++) {
        if (!(i & 7) && i + 7 < start + units_needed) {
            blk->header.occu_flags[i >> 3] = 0;
            i += 7;
        } else {
            blk->header.occu_flags[i >> 3] &= ~((arena_bitmap_t)1 << (i & 7));
        }
    }
}

static inline bool arena_is_object_normal(void *obj)
{
    ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;
    size_t seg_end = (size_t)seg + ARN_NORMAL_HEAP_SZ;

    if ((void *)seg->blocks < obj && obj < (void *)seg_end) {
        return true;
    }

    return false;
}

static inline size_t arena_object_belongs2(void *obj)
{
    if (!arena_is_object_normal(obj)) {
        return 0;
    }

    ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;

    size_t offset = (size_t)obj - (size_t)seg->blocks;

    return offset / ARN_BLOCK_SZ;
}

static inline void arena_free_normal_blocks(int tid)
{
    ArenaNormalHeap *seg = ARN_NORMAL_HEAP_ADDR;

    pthread_mutex_lock(&seg->header.allock);

    size_t bid = tid;
    while (bid) {
        if (bid != (size_t)tid) {
            seg->header.owners[bid] = 0;
        }

        ArenaBlock *blk = &seg->blocks[bid];
        bid = blk->header.next;

        memset(blk, 0, ARN_BLOCK_HEADER_SZ);
        madvise(blk, ARN_BLOCK_SZ, MADV_DONTNEED);
    }

    pthread_mutex_unlock(&seg->header.allock);
}

// ==== IMPLEMENTATION ====

#ifdef ARENA_IMPL__
arena_atomic_bitmap_t arena_tids[ARN_TID_BITMAP_NUM + 1] = {1};

pthread_once_t arena_thread_once = PTHREAD_ONCE_INIT;
pthread_key_t arena_thread_key;

_Thread_local ArenaStack *p_arena_stack = NULL;

void *arena_memory = NULL;

void *arena_alloc(size_t size)
{
    void *res;
    if (size <= ARN_BLOCK_CAP) {
        res = arena_alloc_normal_object(ARN_TID, size);
    } else {
        res = arena_alloc_huge_obj(ARN_TID, size);
    }

    if (res)
        arena_stack_accept(res, size);

    return res;
}

void arena_free(ArenaPointer ptr)
{
    if (!ptr.addr)
        return;
    if (arena_is_object_normal(ptr.addr)) {
        arena_free_normal_object(ptr.addr, ptr.size);
    } else {
        arena_free_huge_obj(ARN_TID, ptr.addr);
    }
}

#endif

#define WITH_ARENA                                                             \
    for (int _current_frame = arena_thread_init();                             \
         0 <= _current_frame &&                                                \
         (size_t)_current_frame < ARN_THD_STK_MAXIMUM_LOC_POINTER_NUM;         \
         _current_frame = (arena_delete_stack_frame(_current_frame), -1))

#endif // ARENA_H__
