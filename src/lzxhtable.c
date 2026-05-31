#include "lzxhtable.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <inttypes.h>

typedef enum put_key_code{
    KEY_INSERTED_KEY_CODE,
    KEY_REPLACED_PUT_KEY_CODE,
    ALLOC_FAILED_ERR_PUT_KEY_CODE,
}PutCode;

typedef enum internal_code{
    OK_INTERNAL_CODE,
    ALLOC_FAILED_ERR_INTERNAL_CODE,
    ILLEGAL_CAPACITY_ERR_INTERNAL_CODE,
    OVERFLOW_ERR_INTERNAL_CODE,
}InternalCode;

#define TRUE  1
#define FALSE 0

typedef unsigned char byte_t;
typedef unsigned char bool_t;
typedef unsigned char lfth_t;
typedef uint16_t      probe_t;

#define LFTH          70
#define PROBE_T_MAX   UINT16_MAX

typedef struct slot{
    bool_t      used;
    probe_t     probe;
    hash_t      key_hash;
    size_t      key_size;
    const void  *key;
    const void  *value;
}Slot;

struct lzxhtable{
    size_t             n; // count of distinct elements
    size_t             m; // count of slots
    size_t             threshold;
    Slot               *slots;
    LZXHTableHashFn    hash_fn;
    LZXHTableCompareFn compare_fn;
    const LZAllocator  *allocator;
};

static bool_t is_power_of_two(size_t value);
static size_t calc_threshold(size_t m, lfth_t lfth);
static hash_t fnv_1a_hash(size_t key_size, const uint8_t *key);
static int default_compare_fn(size_t, hash_t, const void *, size_t, hash_t, const void *);

static int find_slot(const LZXHTable *table, size_t key_size, const void *key, size_t *out_slot_idx, Slot **out_slot);

static PutCode robin_hood_put(
    size_t m,
    Slot *slots,
    size_t key_size,
    hash_t key_fhash,
    const void *key,
    const void *value,
    bool_t must_copy_key,
    LZXHTableCompareFn compare_fn,
    const LZAllocator *allocator,
    void **out_old_value
);
static void migrate_slots(size_t old_m, Slot *old_slots, size_t new_m, Slot *new_slots, LZXHTableCompareFn compare_fn);
static InternalCode grow_slots(LZXHTable *table);
static void *copy_key(size_t key_size, const void *key, const LZAllocator *allocator);

inline bool_t is_power_of_two(size_t value){
    return value != 0 && (value & (value - 1)) == 0;
}

size_t calc_threshold(size_t m, lfth_t lfth){
    return (m * (size_t)lfth) / 100;
}

hash_t fnv_1a_hash(size_t key_size, const uint8_t *key){
    const uint64_t prime = 0x00000100000001b3;
    const uint64_t basis = 0xcbf29ce484222325;
    uint64_t hash = basis;

    for (size_t i = 0; i < key_size; i++){
        hash ^= key[i];
        hash *= prime;
    }

    return hash;
}

inline int default_compare_fn(
    size_t key_a_size,
    hash_t key_a_hash,
    const void *key_a,
    size_t key_b_size,
    hash_t key_b_hash,
    const void *key_b
){
    return key_a_hash == key_b_hash && key_a_size == key_b_size && memcmp(key_a, key_b, key_a_size) == 0;
}

int find_slot(const LZXHTable *table, size_t key_size, const void *key, size_t *out_slot_idx, Slot **out_slot){
    size_t m = table->m;
    Slot *slots = table->slots;
    LZXHTableCompareFn compare_fn = table->compare_fn;

    hash_t key_hash = table->hash_fn(key_size, key);
    probe_t probe = 0;

    for (size_t slot_idx = key_hash & (m - 1); ;slot_idx = (slot_idx + 1) & (m - 1)){
        Slot *slot = &slots[slot_idx];

        if(slot->used){
            if(compare_fn(slot->key_size, slot->key_hash, slot->key, key_size, key_hash, key)){
                if(out_slot_idx){
                    *out_slot_idx = slot_idx;
                }

                if(out_slot){
                    *out_slot = slot;
                }

                return 1;
            }

            if(probe > slot->probe){
                break;
            }

            probe++;
        }else{
            break;
        }
    }

    return 0;
}

PutCode robin_hood_put(
    size_t m,
    Slot *slots,
    size_t moving_key_size,
    hash_t moving_key_hash,
    const void *moving_key,
    const void *moving_value,
    bool_t must_copy_key,
    LZXHTableCompareFn compare_fn,
    const LZAllocator *allocator,
    void **out_old_value
){
    bool_t first_insert = TRUE;
    probe_t moving_probe = 0;

    for (size_t slot_idx = moving_key_hash & (m - 1); ;slot_idx = (slot_idx + 1) & (m - 1)){
        Slot *slot = &slots[slot_idx];

        if(slot->used){
            if(compare_fn(slot->key_size, slot->key_hash, slot->key, moving_key_size, moving_key_hash, moving_key)){
                if(out_old_value){
                    *out_old_value = (void *)slot->value;
                }

                slot->value = moving_value;

                return KEY_REPLACED_PUT_KEY_CODE;
            }

            if(moving_probe > slot->probe){
                if(first_insert){
                    first_insert = FALSE;

                    if(must_copy_key && !(moving_key = copy_key(moving_key_size, moving_key, allocator))){
                        return ALLOC_FAILED_ERR_PUT_KEY_CODE;
                    }
                }

                Slot slot_cpy = *slot;

                slot->used = TRUE;
                slot->probe = moving_probe;
                slot->key_hash = moving_key_hash;
                slot->key_size = moving_key_size;
                slot->key = moving_key;
                slot->value = moving_value;

                moving_probe = slot_cpy.probe;
                moving_key_hash = slot_cpy.key_hash;
                moving_key_size = slot_cpy.key_size;
                moving_key = slot_cpy.key;
                moving_value = (void *)slot_cpy.value;
            }

            assert(moving_probe <= (PROBE_T_MAX - 1));

            moving_probe++;

            continue;
        }

        if(first_insert){
            if(must_copy_key && !(moving_key = copy_key(moving_key_size, moving_key, allocator))){
                return ALLOC_FAILED_ERR_PUT_KEY_CODE;
            }
        }

        slot->used = TRUE;
        slot->probe = moving_probe;
        slot->key_hash = moving_key_hash;
        slot->key_size = moving_key_size;
        slot->key = moving_key;
        slot->value = moving_value;

        break;
    }

    return KEY_INSERTED_KEY_CODE;
}

void migrate_slots(size_t old_m, Slot *old_slots,  size_t new_m, Slot *new_slots, LZXHTableCompareFn compare_fn){
    for (size_t i = 0; i < old_m; i++){
        Slot *old_slot = &old_slots[i];

        if(old_slot->used){
            assert(old_slot->key_size > 0);
            assert(old_slot->key);

            robin_hood_put(
                new_m,
                new_slots,
                old_slot->key_size,
                old_slot->key_hash,
                old_slot->key,
                old_slot->value,
                FALSE,
                compare_fn,
                NULL,
                NULL
            );
        }
    }
}

InternalCode grow_slots(LZXHTable *table){
    size_t old_m = table->m;
    Slot *old_slots = table->slots;
    const LZAllocator *allocator = table->allocator;

    if(old_m > SIZE_MAX / 2){
        return OVERFLOW_ERR_INTERNAL_CODE;
    }

    size_t new_m = old_m * 2;
    Slot *new_slots = MEMORY_ALLOC(allocator, Slot, new_m);

    if(!new_slots){
        return ALLOC_FAILED_ERR_INTERNAL_CODE;
    }

    memset(new_slots, 0, sizeof(Slot) * new_m);
    migrate_slots(old_m, old_slots, new_m, new_slots, table->compare_fn);

    MEMORY_DEALLOC(allocator, old_slots, Slot, old_m);

    table->m = new_m;
    table->threshold = calc_threshold(new_m, LFTH);
    table->slots = new_slots;

    return OK_INTERNAL_CODE;
}

void *copy_key(size_t key_size, const void *key, const LZAllocator *allocator){
    void *cpy_key = MEMORY_ALLOC(allocator, byte_t, key_size);

    if(!cpy_key){
        return NULL;
    }

    memcpy(cpy_key, key, key_size);

    return cpy_key;
}

LZXHTableCode lzxhtable_create(
    size_t m,
    LZXHTableHashFn hash_fn,
    LZXHTableCompareFn compare_fn,
    const LZAllocator *allocator,
    LZXHTable **out_table
){
    if(m == 0 || !is_power_of_two(m)){
        return ILLEGAL_M_ERR_LZXHTABLE_CODE;
    }

    Slot *slots = MEMORY_ALLOC(allocator, Slot, m);
    LZXHTable *table = MEMORY_ALLOC(allocator, LZXHTable, 1);

    if(!slots || !table){
        MEMORY_DEALLOC(allocator, slots, Slot, m);
        MEMORY_DEALLOC(allocator, table, LZXHTable, 1);

        return ALLOC_ERR_LZXHTABLE_CODE;
    }

    memset(slots, 0, sizeof(Slot) * m);

    size_t threshold = calc_threshold(m, LFTH);

    *table = (LZXHTable){
        .m = m,
        .threshold = threshold,
        .slots = slots,
        .hash_fn = hash_fn ? hash_fn : fnv_1a_hash,
        .compare_fn = compare_fn ? compare_fn : default_compare_fn,
        .allocator = allocator
    };

    *out_table = table;

    return OK_LZXHTABLE_CODE;
}

void lzxhtable_destroy(LZXHTable *table){
    if(!table){
        return;
    }

    size_t m = table->m;
    Slot *slots = table->slots;
    const LZAllocator *allocator = table->allocator;

    for (size_t i = 0; i < m; i++){
        Slot *slot = &slots[i];

        if(slot->used){
            MEMORY_DEALLOC(allocator, (void *)slot->key, byte_t, slot->key_size);
        }
    }

    MEMORY_DEALLOC(allocator, slots, Slot, table->m);
    MEMORY_DEALLOC(allocator, table, LZXHTable, 1);
}

inline size_t lzxhtable_len(const LZXHTable *table){
    return table->n;
}

inline size_t lzxhtable_capacity(const LZXHTable *table){
    return table->m;
}

inline hash_t lzxhtable_hash(const LZXHTable *table, size_t key_size, const void *key){
    return table->hash_fn(key_size, key);
}

void lzxhtable_print(const LZXHTable *table, FILE *stream, LZXHTablePrintKey print_key_fn, LZXHTablePrintValue print_value_fn){
    size_t m = table->m;

    for (size_t i = 0; i < m; i++){
        Slot *slot = &table->slots[i];

        if(slot->used){
            fprintf(stream, "%zu: USED SLOT\n", i);
            fprintf(stream, "  Probe: %"PRIu16"\n", slot->probe);
            fprintf(stream, "  Key Size: %zu\n", slot->key_size);

            fprintf(stream, "  Hash: %0lx\n", slot->key_hash);
            fprintf(stream, "  Key: ");
            print_key_fn(stream, slot->key_size, slot->key_hash, slot->key);
            fprintf(stream, "\n");
            fprintf(stream, "  Value: ");
            print_value_fn(stream, slot->value);

            if(i + 1 < m){
                fprintf(stream, "\n");
            }
        }else{
            fprintf(stream, "%zu: UNUSED SLOT\n", i);
        }
    }
}

LZXHTableCode lzxhtable_lookup(const LZXHTable *table, size_t key_size, const void *key, void **out_value){
    if(key_size == 0){
        return ILLEGAL_KEY_SIZE_ERR_LZXHTABLE_CODE;
    }

    Slot *found_slot = NULL;

    if(find_slot(table, key_size, key, NULL, &found_slot)){
        if(out_value){
            *out_value = (void *)found_slot->value;
        }

        return OK_LZXHTABLE_CODE;
    }

    return KEY_NOT_FOUND_LZXHTABLE_CODE;
}

LZXHTableCode lzxhtable_put(
    LZXHTable *table,
    size_t key_size,
    const void *key,
    const void *value,
    int *out_is_replace,
    void **out_old_value
){
    if(key_size == 0){
        return ILLEGAL_KEY_SIZE_ERR_LZXHTABLE_CODE;
    }

    if(table->n >= table->threshold && grow_slots(table) != OK_INTERNAL_CODE){
        return GROW_ERR_LZXHTABLE_CODE;
    }

    hash_t key_hash = table->hash_fn(key_size, key);

    switch (robin_hood_put(
        table->m,
        table->slots,
        key_size,
        key_hash,
        key,
        value,
        TRUE,
        table->compare_fn,
        table->allocator,
        out_old_value
    )){
        case KEY_INSERTED_KEY_CODE:{
            table->n++;

            if(out_is_replace){
                *out_is_replace = FALSE;
            }

            break;
        }case KEY_REPLACED_PUT_KEY_CODE:{
            if(out_is_replace){
                *out_is_replace = TRUE;
            }

            break;
        }case ALLOC_FAILED_ERR_PUT_KEY_CODE:{
            return ALLOC_ERR_LZXHTABLE_CODE;
        }
    }

    return OK_LZXHTABLE_CODE;
}

LZXHTableCode lzxhtable_remove(LZXHTable *table, size_t key_size, const void *key, void **out_value){
    if(key_size == 0){
        return ILLEGAL_KEY_SIZE_ERR_LZXHTABLE_CODE;
    }

    size_t found_slot_idx = 0;
    Slot *found_slot = NULL;

    if(!find_slot(table, key_size, key, &found_slot_idx, &found_slot)){
        return KEY_NOT_FOUND_LZXHTABLE_CODE;
    }

    if(out_value){
        *out_value = (void *)found_slot->value;
    }

    MEMORY_DEALLOC(table->allocator, (void *)found_slot->key, byte_t, found_slot->key_size);

    size_t m = table->m;
    Slot *slots = table->slots;

    for (size_t slot_idx = found_slot_idx & (m - 1); ;slot_idx = (slot_idx + 1) & (m - 1)){
        Slot *slot = &slots[slot_idx];
        Slot *next_slot = &slots[(slot_idx + 1) & (m - 1)];

        if(next_slot->used){
            if(next_slot->probe == 0){
                memset(slot, 0, sizeof(Slot));

                break;
            }

            next_slot->probe--;
            *slot = *next_slot;
        }else{
            memset(slot, 0, sizeof(Slot));

            break;
        }
    }

    table->n--;

    return OK_LZXHTABLE_CODE;
}
