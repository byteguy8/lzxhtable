#ifndef LZMEMORY_H
#define LZMEMORY_H

#include <stddef.h>
#include <setjmp.h>
#include <stdlib.h>

typedef struct lzallocator_ctx{
    jmp_buf *err_buf;
    void    *real_ctx;
}LZAllocatorCtx;

typedef struct lzallocator{
    LZAllocatorCtx ctx;
    void *(*alloc)(const LZAllocatorCtx ctx, size_t size);
    void *(*realloc)(const LZAllocatorCtx ctx, void *ptr, size_t old_size, size_t new_size);
    void (*dealloc)(const LZAllocatorCtx ctx, void *ptr, size_t size);
}LZAllocator;

static inline void *lzalloc(const LZAllocator *allocator, size_t size){
    return allocator ? allocator->alloc(allocator->ctx, size) : malloc(size);
}

static inline void *lzrealloc(const LZAllocator *allocator, void *ptr, size_t old_size, size_t new_size){
    return allocator ? allocator->realloc(
        allocator->ctx,
        ptr,
        old_size,
        new_size
    ) : realloc(ptr, new_size);
}

static inline void lzdealloc(const LZAllocator *allocator, void *ptr, size_t size){
    if (allocator){
        allocator->dealloc(allocator->ctx, ptr, size);
    }else{
        free(ptr);
    }
}

#define MEMORY_ALLOC(_allocator, _type, _count) \
    ((_type *)lzalloc((_allocator), sizeof(_type) * (_count)))

#define MEMORY_REALLOC(_allocator, _ptr, _type, _old_count, _new_count) \
    ((_type *)(lzrealloc((_allocator), (_ptr), sizeof(_type) * (_old_count), sizeof(_type) * (_new_count))))

#define MEMORY_DEALLOC(_allocator, _ptr, _type, _count) \
    (lzdealloc((_allocator), (_ptr), sizeof(_type) * (_count)))

#endif
