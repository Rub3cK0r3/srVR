# srVR

srVR is a small C23 HTTP microservice with one endpoint: `GET /health`. It returns HTTP 200 with `Content-Type: application/json` and `{"status":"ok","message":"pong"}`. Other paths return 404. The sources use the standard C23 `nullptr` keyword.

The service uses a single Linux `epoll` loop. Configuration, listening, epoll, signal and stop descriptors, active connections, and run state are owned by `srvr_ctx`; the lifecycle is `srvr_init`, `srvr_run`, `srvr_stop`, and `srvr_destroy`.

Each accepted connection owns an arena. Request and response buffers are allocated from it, reset after the response, and released when the connection closes. Heap allocations remain only for connection bookkeeping and the arena backing store, once per connection, rather than per request.

## Build and run

```sh
make
./bin/srVR
curl -i http://127.0.0.1:8080/health
```

`config/server.conf` accepts `port`. The server also accepts an optional configuration path as its first argument. Stop it with SIGINT.

`make` builds in C2x mode with warnings-as-errors and AddressSanitizer/UBSan. `make release` builds with `-O3` and without sanitizers. `make test` runs `wrk` against `/health`, then stops the server with SIGINT and checks for sanitizer reports. The test is skipped when `wrk` is not installed.

The service is Linux-specific and handles one request per connection, closing the connection after its response.