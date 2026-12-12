#ifndef SRVR_HTTP_HTTP_HPP
#define SRVR_HTTP_HTTP_HPP

#include "../core/buffer.hpp"

namespace srvr {

bool request_complete(const buffer* request) noexcept;
bool prepare_response(const buffer* request, buffer* response) noexcept;

}  // namespace srvr

#endif
