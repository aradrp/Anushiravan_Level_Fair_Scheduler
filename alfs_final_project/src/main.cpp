#include "alfs/scheduler/Scheduler.hpp"
#include "alfs/utils/Config.hpp"
#include "alfs/utils/Json.hpp"
#include "alfs/utils/Socket.hpp"

#include <cerrno>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

using alfs::utils::UnixDomainSocket;

int main(int argc, char** argv) {
  try {
    alfs::utils::Config cfg;
    try {
      cfg = alfs::utils::parse_config(argc, argv);
    } catch (const std::exception&) {
      alfs::utils::print_usage(argv[0]);
      return 2;
    }

    UnixDomainSocket sock = UnixDomainSocket::connect_or_listen(cfg.socketPath);
    if (!sock.valid()) {
      throw std::runtime_error("failed to open unix domain socket");
    }

    alfs::scheduler::Scheduler sched(cfg.cpuCount, cfg.quantaUs, cfg.enableMeta);

    // Frames can arrive split/merged; also vtime might arrive out-of-order, but output must be in-order.
    std::map<long long, alfs::utils::mjson::Value> pending;
    long long expected = 0;

    bool firstOut = true;
    std::cout << "[\n";

    std::string buffer;
    buffer.reserve(1 << 20);

    char tmp[8192];

    while (true) {
      const long n = sock.recv(tmp, sizeof(tmp));
      if (n == 0) break;  // EOF
      if (n < 0) {
        if (errno == EINTR) continue;
        throw std::runtime_error("recv() failed");
      }

      buffer.append(tmp, tmp + n);

      while (true) {
        std::string one;
        if (!alfs::utils::mjson::extract_one_json_object(buffer, one)) break;

        alfs::utils::mjson::Value root = alfs::utils::mjson::parse(one);
        if (!root.is_object()) continue;

        const long long vtime = alfs::utils::mjson::get_int(root, "vtime", -1);
        if (vtime < 0) continue;

        pending[vtime] = std::move(root);

        // Must not output tick k+1 before tick k was received.
        while (true) {
          const auto it = pending.find(expected);
          if (it == pending.end()) break;

          const alfs::scheduler::Scheduler::TickResult tick = sched.run_tick(expected, it->second);
          pending.erase(it);

          if (!firstOut) std::cout << ",\n";
          firstOut = false;

          std::cout << alfs::scheduler::tick_to_json(tick);
          std::cout.flush();

          expected++;
        }
      }
    }

    sock.close();

    std::cout << "\n]\n";
    std::cout.flush();
    return 0;

  } catch (const std::exception& e) {
    std::cerr << "ERROR: " << e.what() << "\n";
    return 1;
  }
}
