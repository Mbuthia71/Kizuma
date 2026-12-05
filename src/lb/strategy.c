#include "strategy.h"
#include <stdlib.h>
#include <string.h>

lb_state_t* lb_state_create(config_t *config, lb_strategy_t *strategy) {
    lb_state_t *state = calloc(1, sizeof(lb_state_t));
    if (!state) {
        return NULL;
    }
    
    state->config = config;
    state->strategy = strategy;
    state->strategy_data = NULL;
    
    return state;
}

void lb_state_destroy(lb_state_t *state) {
    if (!state) {
        return;
    }
    
    if (state->strategy && state->strategy->destroy) {
        state->strategy->destroy(state);
    }
    
    free(state);
}

struct backend* lb_pick_backend(lb_state_t *state) {
    if (!state || !state->strategy || !state->strategy->pick) {
        return NULL;
    }
    return state->strategy->pick(state);
}

void lb_mark_backend_down(lb_state_t *state, struct backend *backend) {
    if (!state || !state->strategy || !state->strategy->mark_down) {
        return;
    }
    state->strategy->mark_down(state, backend);
}

void lb_mark_backend_up(lb_state_t *state, struct backend *backend) {
    if (!state || !state->strategy || !state->strategy->mark_up) {
        return;
    }
    state->strategy->mark_up(state, backend);
}

typedef struct {
    int current;
} rr_data_t;

static struct backend* rr_pick(lb_state_t *state) {
    if (!state->strategy_data) {
        state->strategy_data = calloc(1, sizeof(rr_data_t));
    }
    
    rr_data_t *data = state->strategy_data;
    int backend_count = config_get_backend_count(state->config);
    
    if (backend_count == 0) {
        return NULL;
    }
    
    int attempts = 0;
    while (attempts < backend_count) {
        struct backend *backend = config_get_backend(state->config, data->current);
        data->current = (data->current + 1) % backend_count;
        
        if (backend && atomic_load(&backend->alive)) {
            return backend;
        }
        attempts++;
    }
    
    return NULL;
}

static void rr_mark_down(lb_state_t *state, struct backend *backend) {
    if (backend) {
        atomic_store(&backend->alive, 0);
    }
}

static void rr_mark_up(lb_state_t *state, struct backend *backend) {
    if (backend) {
        atomic_store(&backend->alive, 1);
    }
}

static void rr_destroy(lb_state_t *state) {
    if (state->strategy_data) {
        free(state->strategy_data);
        state->strategy_data = NULL;
    }
}

static void rr_release(lb_state_t *state, int backend_index) {
    (void)state;
    (void)backend_index;
}

lb_strategy_t* lb_round_robin_strategy(void) {
    static lb_strategy_t strategy = {
        .pick = rr_pick,
        .mark_down = rr_mark_down,
        .mark_up = rr_mark_up,
        .release = rr_release,
        .destroy = rr_destroy
    };
    return &strategy;
}

typedef struct {
    atomic_int *conns;
} lc_data_t;

static struct backend* lc_pick(lb_state_t *state) {
    if (!state->strategy_data) {
        int backend_count = config_get_backend_count(state->config);
        lc_data_t *data = calloc(1, sizeof(lc_data_t));
        data->conns = calloc(backend_count, sizeof(atomic_int));
        for (int i = 0; i < backend_count; i++) {
            atomic_init(&data->conns[i], 0);
        }
        state->strategy_data = data;
    }
    
    lc_data_t *data = state->strategy_data;
    int backend_count = config_get_backend_count(state->config);
    
    if (backend_count == 0) {
        return NULL;
    }
    
    struct backend *best = NULL;
    int min_conns = -1;
    int best_index = -1;
    
    for (int i = 0; i < backend_count; i++) {
        struct backend *backend = config_get_backend(state->config, i);
        if (!backend || !atomic_load(&backend->alive)) {
            continue;
        }
        
        int conns = atomic_load(&data->conns[i]);
        if (min_conns == -1 || conns < min_conns) {
            min_conns = conns;
            best = backend;
            best_index = i;
        }
    }
    
    if (best && best_index >= 0) {
        atomic_fetch_add(&data->conns[best_index], 1);
    }
    
    return best;
}

static void lc_mark_down(lb_state_t *state, struct backend *backend) {
    if (backend) {
        atomic_store(&backend->alive, 0);
    }
}

static void lc_mark_up(lb_state_t *state, struct backend *backend) {
    if (backend) {
        atomic_store(&backend->alive, 1);
    }
}

static void lc_destroy(lb_state_t *state) {
    if (state->strategy_data) {
        lc_data_t *data = state->strategy_data;
        if (data->conns) {
            free(data->conns);
        }
        free(data);
        state->strategy_data = NULL;
    }
}

static void lc_release(lb_state_t *state, int backend_index) {
    if (!state->strategy_data) {
        return;
    }
    
    lc_data_t *data = state->strategy_data;
    int backend_count = config_get_backend_count(state->config);
    
    if (backend_index >= 0 && backend_index < backend_count && data->conns) {
        int current = atomic_load(&data->conns[backend_index]);
        if (current > 0) {
            atomic_fetch_sub(&data->conns[backend_index], 1);
        }
    }
}

lb_strategy_t* lb_least_conn_strategy(void) {
    static lb_strategy_t strategy = {
        .pick = lc_pick,
        .mark_down = lc_mark_down,
        .mark_up = lc_mark_up,
        .release = lc_release,
        .destroy = lc_destroy
    };
    return &strategy;
}
