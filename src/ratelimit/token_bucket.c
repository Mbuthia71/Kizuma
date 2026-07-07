#include "token_bucket.h"
#include <string.h>

void token_bucket_init(token_bucket_t *bucket, uint32_t capacity, uint32_t refill_rate) {
    memset(bucket, 0, sizeof(token_bucket_t));
    bucket->tokens = capacity;
    bucket->capacity = capacity;
    bucket->refill_rate = refill_rate;
    clock_gettime(CLOCK_MONOTONIC, &bucket->last_refill);
}

static uint64_t timespec_to_ms(const struct timespec *ts) {
    return (uint64_t)ts->tv_sec * 1000 + ts->tv_nsec / 1000000;
}

void token_bucket_refill(token_bucket_t *bucket) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    
    uint64_t elapsed_ms = timespec_to_ms(&now) - timespec_to_ms(&bucket->last_refill);
    
    if (elapsed_ms >= 1000) {
        uint32_t tokens_to_add = (elapsed_ms / 1000) * bucket->refill_rate;
        bucket->tokens += tokens_to_add;
        if (bucket->tokens > bucket->capacity) {
            bucket->tokens = bucket->capacity;
        }
        bucket->last_refill = now;
    }
}

int token_bucket_consume(token_bucket_t *bucket, uint32_t tokens) {
    token_bucket_refill(bucket);
    
    if (bucket->tokens >= tokens) {
        bucket->tokens -= tokens;
        return 1;
    }
    
    return 0;
}
