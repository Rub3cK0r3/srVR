# srVR

srVR is a small Orthodox C++20 HTTP microservice with one endpoint: `GET /health`. It returns HTTP 200 with `Content-Type: application/json` and `{"status":"ok","message":"pong"}`. Other paths return 404. It is built without exceptions or RTTI.

The service uses a single Linux `epoll` loop. The `srvr::Server` instance owns its listening, epoll, signal and stop descriptors, active connections, and run state. Descriptors and connection arenas use RAII for cleanup.

Each accepted connection owns an arena. Request and response buffers are allocated from it, reset after the response, and released when the connection closes. Heap allocations remain limited to connection bookkeeping and one arena backing store per connection, rather than per request.

## Build and run

```sh
make
./bin/srVR
curl -i http://127.0.0.1:8080/health
```

`config/server.conf` accepts `port`. The server also accepts an optional configuration path as its first argument. Stop it with SIGINT.

`make` builds in C++20 mode with exceptions and RTTI disabled, warnings-as-errors, and AddressSanitizer/UBSan. `make release` builds with `-O3` and without sanitizers. `make test` runs `wrk` against `/health`, then stops the server with SIGINT and checks for sanitizer reports. The test is skipped when `wrk` is not installed.

The service is Linux-specific and handles one request per connection, closing the connection after its response.

## Usage
![srVR Live Demo](usage.png)
