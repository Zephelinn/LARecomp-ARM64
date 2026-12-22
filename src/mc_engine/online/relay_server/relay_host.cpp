// android: the relay inside the game, for System Link between devices on one network with no PC.
//
// The SDK's online client (rex/system/mcla_online.h) looks for a relay on the local network when
// mcla_online_server is empty or "auto": it broadcasts "LARECOMP_RELAY?" to UDP 31002. When nobody answers it asks
// this file to start one here: relay_server.cpp (compiled with LARECOMP_RELAY_EMBEDDED) runs on a thread with its
// files (relay_state.txt, server.toml, mods/) in <files>/relay/, and a second thread answers the broadcasts
// ("LARECOMP_RELAY! <port>"), so the next device to switch online finds this one. So the first device to switch
// online hosts, and the others join it: SYSTEM LINK > ONLINE on both, then CREATE MATCH on one and QUICK MATCH
// on the other.

#include <rex/filesystem.h>
#include <rex/system/mcla_online.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

#include "../online_common.h"

int LarecompRelayMain(int argc, char** argv);  // relay_server.cpp

namespace {

namespace mo = rex::system::mcla_online;

std::atomic<bool> g_started{false};

void AnswerDiscovery(uint16_t relay_port) {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(mo::kDiscoveryPort);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        LARECOMP_APP_ERROR("[relay-host] cannot answer relay searches: UDP {} is taken", mo::kDiscoveryPort);
        close(fd);
        return;
    }
    char answer[64];
    const int answer_len = std::snprintf(answer, sizeof(answer), "%s %u", mo::kDiscoveryAnswer, relay_port);
    for (;;) {
        char buf[64];
        sockaddr_in from{};
        socklen_t len = sizeof(from);
        const int n = recvfrom(fd, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &len);
        if (n == int(sizeof(mo::kDiscoveryAsk) - 1) && std::memcmp(buf, mo::kDiscoveryAsk, n) == 0)
            sendto(fd, answer, answer_len, 0, reinterpret_cast<sockaddr*>(&from), len);
    }
}

bool StartRelay(uint16_t port) {
    if (g_started.exchange(true)) return true;
    std::error_code ec;
    const std::filesystem::path dir = rex::filesystem::GetExecutableFolder() / "relay";
    std::filesystem::create_directories(dir, ec);
    // relay_server.cpp keeps its files next to argv[0]
    std::thread([exe = (dir / "larecomp_relay").string(), port] {
        std::string port_text = std::to_string(port);
        std::string any = "0.0.0.0";
        char* argv[] = {const_cast<char*>(exe.c_str()), any.data(), port_text.data(), nullptr};
        const int code = LarecompRelayMain(3, argv);
        LARECOMP_APP_ERROR("[relay-host] the relay stopped (code {})", code);
    }).detach();
    std::thread(AnswerDiscovery, port).detach();
    // The relay binds within a moment; the client keeps registering until it answers.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    LARECOMP_APP_INFO("[relay-host] relay started on UDP {} (files in {})", port, dir.string());
    return true;
}

const bool g_registered = (mo::SetRelayStarter(&StartRelay), true);

}  // namespace
