#include "alfs/utils/Socket.hpp"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace alfs::utils {

UnixDomainSocket::UnixDomainSocket(UnixDomainSocket&& other) noexcept {
  fd_ = other.fd_;
  other.fd_ = -1;
}

UnixDomainSocket& UnixDomainSocket::operator=(UnixDomainSocket&& other) noexcept {
  if (this == &other) return *this;
  close();
  fd_ = other.fd_;
  other.fd_ = -1;
  return *this;
}

UnixDomainSocket::~UnixDomainSocket() {
  close();
}

void UnixDomainSocket::close() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

long UnixDomainSocket::recv(void* buf, std::size_t len) const {
  if (fd_ < 0) {
    errno = EBADF;
    return -1;
  }
  return ::recv(fd_, buf, len, 0);
}

UnixDomainSocket UnixDomainSocket::connect_or_listen(const std::string& path) {
  // 1) Try client mode first.
  {
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd >= 0) {
      sockaddr_un addr{};
      addr.sun_family = AF_UNIX;
      std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path.c_str());

      if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        return UnixDomainSocket(fd);
      }
      ::close(fd);
    }
  }

  // 2) Fallback: server mode (listen + accept 1 connection).
  const int sfd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (sfd < 0) {
    throw std::runtime_error("socket() failed");
  }

  ::unlink(path.c_str());

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path.c_str());

  if (::bind(sfd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    const int err = errno;
    ::close(sfd);
    throw std::runtime_error(std::string("bind() failed: ") + std::strerror(err));
  }

  if (::listen(sfd, 1) != 0) {
    const int err = errno;
    ::close(sfd);
    throw std::runtime_error(std::string("listen() failed: ") + std::strerror(err));
  }

  const int cfd = ::accept(sfd, nullptr, nullptr);
  const int err = errno;
  ::close(sfd);

  if (cfd < 0) {
    throw std::runtime_error(std::string("accept() failed: ") + std::strerror(err));
  }

  return UnixDomainSocket(cfd);
}

}  // namespace alfs::utils
