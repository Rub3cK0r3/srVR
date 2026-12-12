#include "../../include/http/http.hpp"

#include <cstdio>
#include <cstring>

#include "../../include/core/span.hpp"

namespace srvr {
namespace {

int route_request(const_span request) noexcept {
  const byte crlf[] = {'\r', '\n'};
  const size line_end = span_find_sequence(request, const_span{crlf, 2});
  if (line_end == request.length) {
    return -1;
  }

  const_span line{};
  if (!span_slice(request, 0, line_end, &line)) {
    return -1;
  }
  const size first = span_find_byte(line, static_cast<byte>(' '));
  if (first == 0 || first == line.length) {
    return -1;
  }
  const_span remainder{};
  if (!span_slice(line, first + 1, line.length - first - 1, &remainder)) {
    return -1;
  }
  const size second = span_find_byte(remainder, static_cast<byte>(' '));
  if (second == remainder.length || second == 0) {
    return -1;
  }

  const_span method{};
  const_span target{};
  const_span version{};
  if (!span_slice(line, 0, first, &method) ||
      !span_slice(remainder, 0, second, &target) ||
      !span_slice(remainder, second + 1, remainder.length - second - 1,
                  &version) ||
      span_find_byte(version, static_cast<byte>(' ')) != version.length) {
    return -1;
  }

  const byte get[] = {'G', 'E', 'T'};
  const byte health[] = {'/', 'h', 'e', 'a', 'l', 't', 'h'};
  const byte http_10[] = {'H', 'T', 'T', 'P', '/', '1', '.', '0'};
  const byte http_11[] = {'H', 'T', 'T', 'P', '/', '1', '.', '1'};
  if (!span_equals(version, const_span{http_10, sizeof(http_10)}) &&
      !span_equals(version, const_span{http_11, sizeof(http_11)})) {
    return -1;
  }
  if (span_equals(method, const_span{get, 3}) &&
      span_equals(target, const_span{health, 7})) {
    return 200;
  }
  return 404;
}

}  // namespace

bool request_complete(const buffer* request) noexcept {
  if (request == nullptr || request->length > request->capacity ||
      (request->length != 0 && request->data == nullptr)) {
    return false;
  }
  const byte end[] = {'\r', '\n', '\r', '\n'};
  const const_span data{request->data, request->length};
  return span_find_sequence(data, const_span{end, 4}) != data.length;
}

bool prepare_response(const buffer* request, buffer* response) noexcept {
  if (request == nullptr || response == nullptr ||
      request->length > request->capacity ||
      (request->length != 0 && request->data == nullptr) ||
      response->data == nullptr || response->capacity == 0) {
    return false;
  }

  int status = route_request(const_span{request->data, request->length});
  if (status == -1) {
    status = 400;
  }
  const char* reason = status == 200 ? "OK" :
                       status == 404 ? "Not Found" : "Bad Request";
  const char* body = status == 200
                         ? "{\"status\":\"ok\",\"message\":\"pong\"}"
                         : "{\"status\":\"not_found\"}";

  response->length = 0;
  const int written = ::snprintf(
      reinterpret_cast<char*>(response->data), response->capacity,
      "HTTP/1.1 %d %s\r\n"
      "Content-Type: application/json\r\n"
      "Content-Length: %zu\r\n"
      "Connection: close\r\n\r\n%s",
      status, reason, ::strlen(body), body);
  if (written < 0 || static_cast<size>(written) >= response->capacity) {
    return false;
  }
  response->length = static_cast<size>(written);
  return true;
}

}  // namespace srvr
