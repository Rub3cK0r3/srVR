#ifndef SRVR_SERVER_HPP
#define SRVR_SERVER_HPP

namespace srvr {

class Server final {
 public:
  Server() noexcept;
  ~Server();

  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;
  Server(Server&&) = delete;
  Server& operator=(Server&&) = delete;

  int initialize(const char* config_path);
  int run();
  void stop() noexcept;

 private:
  struct Impl;
  Impl* impl_;
};

}  // namespace srvr

#endif
