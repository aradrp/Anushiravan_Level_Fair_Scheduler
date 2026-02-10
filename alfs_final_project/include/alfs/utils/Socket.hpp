#pragma once

#include <cstddef>
#include <string>

namespace alfs::utils {

// Small RAII wrapper around a Unix Domain Stream Socket.
//
// The judge may run either of these topologies:
// 1) Scheduler listens on <socketPath>, judge connects and sends frames.
// 2) Judge listens, scheduler connects.
//
// To make local testing easier, we implement "connect-first, fallback to listen".
class UnixDomainSocket {
 public:
  UnixDomainSocket() = default;
  explicit UnixDomainSocket(int fd) : fd_(fd) {}

  UnixDomainSocket(const UnixDomainSocket&) = delete;
  UnixDomainSocket& operator=(const UnixDomainSocket&) = delete;

  UnixDomainSocket(UnixDomainSocket&& other) noexcept;
  UnixDomainSocket& operator=(UnixDomainSocket&& other) noexcept;

  ~UnixDomainSocket();

  static UnixDomainSocket connect_or_listen(const std::string& path);

  int fd() const { return fd_; }
  bool valid() const { return fd_ >= 0; }

  void close();

  // Thin wrapper for ::recv.
  // Returns:
  //   >0: bytes read
  //   0 : EOF
  //   <0: error (errno set)
  long recv(void* buf, std::size_t len) const;

 private:
  int fd_{-1};
};

}  // namespace alfs::utils
