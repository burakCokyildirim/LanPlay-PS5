// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_local_ip.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#if CLOUDPLAY_PS5
extern "C" int ps5_socket_close(int socket_id);
#endif

namespace lanplay {
namespace {

void close_socket(int fd) {
#if CLOUDPLAY_PS5
    (void)ps5_socket_close(fd);
#else
    (void)close(fd);
#endif
}

} // namespace

std::string local_ipv4_address() {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return {};
    sockaddr_in remote{};
    remote.sin_family = AF_INET;
    remote.sin_port = htons(53);
    // Any routable address works: connect() on UDP only selects the route.
    inet_pton(AF_INET, "1.1.1.1", &remote.sin_addr);
    std::string result;
    if (connect(fd, reinterpret_cast<sockaddr *>(&remote), sizeof(remote)) == 0) {
        sockaddr_in local{};
        socklen_t size = sizeof(local);
        char text[INET_ADDRSTRLEN]{};
        if (getsockname(fd, reinterpret_cast<sockaddr *>(&local), &size) == 0 &&
            local.sin_addr.s_addr != htonl(INADDR_ANY) &&
            inet_ntop(AF_INET, &local.sin_addr, text, sizeof(text)))
            result = text;
    }
    close_socket(fd);
    return result;
}

} // namespace lanplay
