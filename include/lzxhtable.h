#ifndef LZXHTABLE_H
#define LZXHTABLE_H

#include "lzmemory.h"

#include <stdio.h>
#include <stddef.h>
#include <stdint.h>

typedef enum lzxhtable_code{
    OK_LZXHTABLE_CODE,
    KEY_NOT_FOUND_LZXHTABLE_CODE,
    ILLEGAL_M_ERR_LZXHTABLE_CODE,
    ILLEGAL_KEY_SIZE_ERR_LZXHTABLE_CODE,
    ALLOC_ERR_LZXHTABLE_CODE,
    GROW_ERR_LZXHTABLE_CODE,
    OUT_OF_BOUNDS_ERR_LZXHTABLE_CODE,
}LZXHTableCode;

typedef uint64_t hash_t;
typedef hash_t(*LZXHTableHashFn)(size_t, const uint8_t *);
typedef int(*LZXHTableCompareFn)(size_t, hash_t, const void *, size_t, hash_t, const void *);
typedef void(*LZXHTablePrintKey)(FILE *, size_t, hash_t, const void *);
typedef void(*LZXHTablePrintValue)(FILE *, const void *);
typedef struct lzxhtable LZXHTable;

LZXHTableCode lzxhtable_create(
    size_t m,
    LZXHTableHashFn hash_fn,
    LZXHTableCompareFn compare_fn,
    const LZAllocator *allocator,
    LZXHTable **out_table
);
void lzxhtable_destroy(LZXHTable *table);

size_t lzxhtable_len(const LZXHTable *table);
size_t lzxhtable_capacity(const LZXHTable *table);
hash_t lzxhtable_hash(const LZXHTable *table, size_t key_size, const void *key);
void lzxhtable_print(const LZXHTable *table, FILE *stream, LZXHTablePrintKey print_key_fn, LZXHTablePrintValue print_value_fn);
LZXHTableCode lzxhtable_lookup(const LZXHTable *table, size_t key_size, const void *key, void **out_value);
LZXHTableCode lzxhtable_put(LZXHTable *table, size_t key_size, const void *key, const void *value, int *out_is_replace, void **out_old_value);
LZXHTableCode lzxhtable_remove(LZXHTable *table, size_t key_size, const void *key, void **out_value);

#define LZXHTABLE_PUT(_table, _key_size, _key, _value, _out_value) lzxhtable_put(_table, _key_size, _key, _value, NULL, _out_value)

#endif
