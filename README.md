# srVR

`srVR` is a small Linux systems-programming exercise in C++20: a non-blocking
HTTP service built on sockets and `epoll`, with one useful endpoint:
`GET /health`.

The point is to make a systems service reviewable: follow a connection from
`accept4()` through fixed storage and the event loop to response and cleanup.
It is a learning/portfolio project, not a production HTTP server or a
performance claim.

## Build and run

```sh
make            # debug build (ASan + UBSan)
make release    # optimized build
```

The only configuration setting is `port=8080`; a missing file uses port 8080.
Stop with SIGINT or SIGTERM. GNU Make is the only build system. Debug and
release objects are separate and header dependencies are tracked.


The invalid configuration should fail during initialization. In terminal 1,
press Ctrl-C and confirm the server exits. Start it again, then run a second
instance with the same config; it should fail because the port is occupied.
Finally, connect with `nc 127.0.0.1 18080`, send an incomplete request line
(for example `GET /health HTTP/1.1`), and leave the connection idle: the server
should close it after the 10-second inactivity timeout. `nc` is only needed for
the connection checks. To check a malformed request too, send `GET\r\n\r\n`
with `printf 'GET\r\n\r\n' | nc -N 127.0.0.1 18080`; expect HTTP 400. Some
`nc` variants use `-q 1` instead of `-N`.

Repeat the route checks after `make release`. These steps verify observable
behavior and a few lifecycle/error paths; they are not exhaustive unit tests,
pool-saturation tests, or a load test. For a systems review, trace the remaining
cases in code: partial writes, `EAGAIN`, pool exhaustion, stale epoll events,
and allocation failure.

## Design

```text
main -> srvr::Server -> epoll loop
                           ├─ connection_pool: fixed slots and buffers
                           └─ HTTP: bounded request-line handling and response
```

- One pool allocation at initialization; up to 1024 slots, each with an
  8192-byte request buffer and 512-byte response buffer. No allocation per
  accepted connection or request.
- `epoll_event.data.u64` stores slot index plus generation, not a connection
  pointer. Release advances the generation so queued events for an old slot
  occupant are rejected.
- `srvr::fd` owns individual Linux descriptors. The server transfers an
  accepted descriptor to its slot and closes it when that slot is released.
- `core/` holds project-sized integer aliases, bounded non-owning spans, and
  the buffer shape. `http/` does not depend on sockets or epoll.
- One event-loop thread handles connections. `eventfd` lets `stop()` wake the
  loop; `signalfd` handles SIGINT/SIGTERM. Idle connections have a 10-second
  read/write-progress timeout.

## Scope and evidence

This is not a general HTTP parser. It recognizes the request line and uses the
header terminator to decide when input is complete; it does not validate the
full header grammar, support request bodies, keep-alive, or multiple requests
per connection. Other paths/methods currently receive 404. Treat those as
known limits, not hidden features.

No throughput or latency numbers are claimed. Measure them with a repeatable
workload before making performance claims.