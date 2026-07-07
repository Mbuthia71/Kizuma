# Kizuma Architecture

## Concurrency Model

Kizuma uses a **single-threaded epoll event loop** instead of thread-per-connection. This is the same model used by nginx and Envoy, allowing the proxy to scale to tens of thousands of concurrent connections without the memory overhead of per-thread stacks (~8MB each).

For multi-core scaling, multiple event loops can be spawned (one per core) with `SO_REUSEPORT` to let the kernel load-balance incoming connections across them.

## Connection State Machine

Every connection (client-side and backend-side) is represented by a `conn_t` struct with an explicit state:

```c
typedef enum {
    CONN_STATE_READING_HEADERS,
    CONN_STATE_READING_BODY,
    CONN_STATE_FORWARDING,
    CONN_STATE_WAITING_BACKEND_RESPONSE,
    CONN_STATE_DONE,
    CONN_STATE_ERROR
} conn_state_t;
```

The epoll event loop notifies when a file descriptor is readable or writable. The handler advances the appropriate connection through its state machine based on the current state and event type.

## Buffering Strategy

Each connection has four fixed-size ring buffers (8KB each):

- `client_read_buf`: Data read from client, waiting to be processed/forwarded
- `client_write_buf`: Data waiting to be written to client
- `backend_read_buf`: Data read from backend, waiting to be forwarded to client
- `backend_write_buf`: Data waiting to be written to backend

Fixed-size ring buffers avoid allocation storms under load—a common failure point for naive proxies.

## Load Balancing

Load balancing strategies are pluggable via a simple interface:

```c
typedef struct {
    struct backend* (*pick)(struct lb_state*);
    void (*mark_down)(struct lb_state*, struct backend*);
    void (*mark_up)(struct lb_state*, struct backend*);
} lb_strategy_t;
```

This allows new strategies (least-connections, weighted round-robin, etc.) to be added without modifying core proxy logic.

## Health Checking

A background thread periodically pings all configured backends. Backend structs have an atomic `alive` flag that the hot path reads without locking, ensuring health-check logic never blocks request processing.

## Rate Limiting

Token bucket rate limiting is implemented per client IP using a hash map. Buckets are refilled on a timer or lazily on access. Rate limiting occurs before backend selection, rejecting requests before a backend connection is opened.

## Module Organization

```
src/
├── main.c              — CLI entrypoint, config load, signal handling
├── config.c/.h         — Configuration file parser
├── net/
│   ├── listener.c/.h   — Epoll event loop, accept handling
│   ├── conn.c/.h       — Connection state machine
│   └── pool.c/.h       — Backend connection pooling (milestone ~50)
├── http/
│   ├── parser.c/.h     — HTTP/1.1 request/response parsing
│   └── keepalive.c/.h  — Keep-alive framing (Content-Length/chunked)
├── lb/
│   ├── strategy.c/.h   — Pluggable load balancing strategies
│   └── healthcheck.c/.h — Background health checking thread
├── ratelimit/
│   └── token_bucket.c/.h — Per-IP rate limiting
├── tls/
│   └── tls_termination.c/.h — OpenSSL wrapper (milestone ~100)
└── util/
    ├── log.c/.h        — Logging utilities
    └── ring_buffer.c/.h — Fixed-size ring buffers
```

## Design Principles

1. **Zero allocations on hot path**: All buffers are pre-allocated per connection
2. **Explicit state machines**: No implicit state—connection state is always clear
3. **Pluggable strategies**: Load balancing, rate limiting, etc. are swappable
4. **Non-blocking I/O only**: No blocking calls in the event loop
5. **Atomic hot path reads**: Health checks and stats use atomics to avoid locks
