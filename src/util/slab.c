#include "slab.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define SLAB_SIZE (64 * 1024)

typedef struct slab {
    void *memory;
    size_t capacity;
    size_t used;
    bool *bitmap;
    struct slab *next;
} slab_t;

static const size_t slab_class_sizes[SLAB_NUM_CLASSES] = {
    64, 256, 1024, 4096, 16384
};

void slab_init(slab_allocator_t *alloc) {
    if (!alloc) {
        return;
    }
    
    for (int i = 0; i < SLAB_NUM_CLASSES; i++) {
        alloc->classes[i].size = slab_class_sizes[i];
        alloc->classes[i].capacity = 0;
        alloc->classes[i].used = 0;
        alloc->classes[i].slabs = NULL;
    }
    
    alloc->total_allocated = 0;
    alloc->total_freed = 0;
    
    LOG_INFO("Slab allocator initialized");
}

static slab_t* slab_create(size_t obj_size) {
    slab_t *slab = calloc(1, sizeof(slab_t));
    if (!slab) {
        return NULL;
    }
    
    size_t num_objects = SLAB_SIZE / obj_size;
    slab->memory = malloc(SLAB_SIZE);
    if (!slab->memory) {
        free(slab);
        return NULL;
    }
    
    slab->capacity = num_objects;
    slab->used = 0;
    slab->bitmap = calloc(num_objects, sizeof(bool));
    if (!slab->bitmap) {
        free(slab->memory);
        free(slab);
        return NULL;
    }
    
    slab->next = NULL;
    return slab;
}

static void slab_destroy_page(slab_t *slab) {
    if (!slab) {
        return;
    }
    
    if (slab->memory) {
        free(slab->memory);
    }
    
    if (slab->bitmap) {
        free(slab->bitmap);
    }
    
    free(slab);
}

void slab_destroy(slab_allocator_t *alloc) {
    if (!alloc) {
        return;
    }
    
    for (int i = 0; i < SLAB_NUM_CLASSES; i++) {
        slab_t *slab = alloc->classes[i].slabs;
        while (slab) {
            slab_t *next = slab->next;
            slab_destroy_page(slab);
            slab = next;
        }
    }
}

size_t slab_get_class_index(size_t size) {
    for (int i = 0; i < SLAB_NUM_CLASSES; i++) {
        if (size <= slab_class_sizes[i]) {
            return i;
        }
    }
    return SLAB_NUM_CLASSES - 1;
}

void* slab_alloc(slab_allocator_t *alloc, size_t size) {
    if (!alloc || size == 0) {
        return NULL;
    }
    
    size_t class_idx = slab_get_class_index(size);
    slab_class_t *class = &alloc->classes[class_idx];
    
    slab_t *slab = class->slabs;
    while (slab) {
        if (slab->used < slab->capacity) {
            for (size_t i = 0; i < slab->capacity; i++) {
                if (!slab->bitmap[i]) {
                    slab->bitmap[i] = true;
                    slab->used++;
                    class->used++;
                    alloc->total_allocated++;
                    
                    void *ptr = (char*)slab->memory + (i * class->size);
                    return ptr;
                }
            }
        }
        slab = slab->next;
    }
    
    slab_t *new_slab = slab_create(class->size);
    if (!new_slab) {
        return NULL;
    }
    
    new_slab->next = class->slabs;
    class->slabs = new_slab;
    
    new_slab->bitmap[0] = true;
    new_slab->used = 1;
    class->used++;
    alloc->total_allocated++;
    
    return new_slab->memory;
}

void slab_free(slab_allocator_t *alloc, void *ptr) {
    if (!alloc || !ptr) {
        return;
    }
    
    for (int i = 0; i < SLAB_NUM_CLASSES; i++) {
        slab_class_t *class = &alloc->classes[i];
        slab_t *slab = class->slabs;
        
        while (slab) {
            if ((char*)ptr >= (char*)slab->memory && 
                (char*)ptr < (char*)slab->memory + SLAB_SIZE) {
                
                size_t offset = (char*)ptr - (char*)slab->memory;
                size_t obj_idx = offset / class->size;
                
                if (obj_idx < slab->capacity && slab->bitmap[obj_idx]) {
                    slab->bitmap[obj_idx] = false;
                    slab->used--;
                    class->used--;
                    alloc->total_freed++;
                    return;
                }
            }
            slab = slab->next;
        }
    }
}

void slab_stats(slab_allocator_t *alloc) {
    if (!alloc) {
        return;
    }
    
    printf("=== Slab Allocator Stats ===\n");
    printf("Total allocated: %zu\n", alloc->total_allocated);
    printf("Total freed: %zu\n", alloc->total_freed);
    printf("Active allocations: %zu\n", alloc->total_allocated - alloc->total_freed);
    printf("\nPer-class stats:\n");
    
    for (int i = 0; i < SLAB_NUM_CLASSES; i++) {
        slab_class_t *class = &alloc->classes[i];
        printf("  Class %d (size=%zu): used=%zu, slabs=%d\n", 
               i, class->size, class->used, 
               class->slabs ? 1 : 0);
    }
}
