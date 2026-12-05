#ifndef SLAB_H
#define SLAB_H

#include <stddef.h>
#include <stdbool.h>

#define SLAB_NUM_CLASSES 5

typedef struct slab slab_t;

typedef struct {
    size_t size;
    size_t capacity;
    size_t used;
    slab_t *slabs;
} slab_class_t;

typedef struct {
    slab_class_t classes[SLAB_NUM_CLASSES];
    size_t total_allocated;
    size_t total_freed;
} slab_allocator_t;

void slab_init(slab_allocator_t *alloc);
void slab_destroy(slab_allocator_t *alloc);
void* slab_alloc(slab_allocator_t *alloc, size_t size);
void slab_free(slab_allocator_t *alloc, void *ptr);
size_t slab_get_class_index(size_t size);
void slab_stats(slab_allocator_t *alloc);

#endif
