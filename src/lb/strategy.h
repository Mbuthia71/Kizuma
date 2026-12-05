#ifndef LB_STRATEGY_H
#define LB_STRATEGY_H

#include "../config.h"

typedef struct lb_state lb_state_t;

typedef struct backend* (*lb_pick_fn)(lb_state_t*);
typedef void (*lb_mark_down_fn)(lb_state_t*, struct backend*);
typedef void (*lb_mark_up_fn)(lb_state_t*, struct backend*);
typedef void (*lb_release_fn)(lb_state_t*, int backend_index);
typedef void (*lb_destroy_fn)(lb_state_t*);

typedef struct {
    lb_pick_fn pick;
    lb_mark_down_fn mark_down;
    lb_mark_up_fn mark_up;
    lb_release_fn release;
    lb_destroy_fn destroy;
} lb_strategy_t;

struct lb_state {
    config_t *config;
    lb_strategy_t *strategy;
    void *strategy_data;
};

lb_state_t* lb_state_create(config_t *config, lb_strategy_t *strategy);
void lb_state_destroy(lb_state_t *state);
struct backend* lb_pick_backend(lb_state_t *state);
void lb_mark_backend_down(lb_state_t *state, struct backend *backend);
void lb_mark_backend_up(lb_state_t *state, struct backend *backend);

lb_strategy_t* lb_round_robin_strategy(void);
lb_strategy_t* lb_least_conn_strategy(void);

#endif
