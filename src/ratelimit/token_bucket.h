#ifndef TOKEN_BUCKET_H
#define TOKEN_BUCKET_H

#include <stdint.h>
#include <time.h>

#define BUCKET_CAPACITY 100
#define REFILL_RATE 10

typedef struct {
    uint32_t tokens;
    uint32_t capacity;
    uint32_t refill_rate;
    struct timespec last_refill;
} token_bucket_t;

void token_bucket_init(token_bucket_t *bucket, uint32_t capacity, uint32_t refill_rate);
int token_bucket_consume(token_bucket_t *bucket, uint32_t tokens);
void token_bucket_refill(token_bucket_t *bucket);

#endif
