# Kizuma

A high-performance reverse proxy written in C using epoll for scalable event-driven I/O.

## Architecture

Kizuma uses a single-threaded epoll event loop (with support for multi-threaded scaling via `SO_REUSEPORT`) rather than thread-per-connection, allowing it to handle tens of thousands of concurrent connections efficiently.

### Core Components

- **net/listener.c**: Epoll-based accept loop and event dispatcher
- **net/conn.c**: Per-connection state machine with explicit states
- **util/ring_buffer.c**: Fixed-size ring buffers to avoid allocation storms
- **config.c**: Simple key-value configuration parser
- **lb/strategy.c**: Pluggable load balancing strategies (round-robin, least-conn)
- **lb/healthcheck.c**: Background health checking thread
- **http/parser.c**: HTTP/1.1 request/response parser
- **ratelimit/**: Token bucket rate limiting per client IP

## Building

**Note**: Kizuma uses Linux-specific system calls (epoll) and is designed to run on Linux. Use WSL, Docker, or a Linux VM to build and run on Windows.

```bash
make
```

## Running

```bash
# Basic usage (default: 0.0.0.0:8080)
./kizuma

# With config file
./kizuma -c kizuma.conf

# Custom host/port
./kizuma -h 127.0.0.1 -p 8080

# Verbose logging
./kizuma -v
```

## Configuration

Configuration file format (key-value pairs):

```
listen_host = 0.0.0.0
listen_port = 8080
timeout_ms = 30000
max_connections = 10000
backend = 127.0.0.1:3000
backend = 127.0.0.1:3001
backend = 127.0.0.1:3002
```

## Connection State Machine

Each connection progresses through explicit states:

```
READING_HEADERS → READING_BODY → FORWARDING → WAITING_BACKEND_RESPONSE → DONE
```

The epoll event loop advances connections through these states based on socket readability/writability.

## Milestones

- **v0.1**: Basic epoll skeleton with connection state machine ✅
- **~20**: HTTP parsing, load balancing strategies, health checks ✅
- **~50**: Backend connection pooling, graceful drain (pending)
- **~100**: Rate limiting, TLS termination, circuit breakers (rate limiting ✅, TLS pending)

## License

MIT
