#ifdef _WIN32
#define NOMINMAX
#define FD_SETSIZE 128
#include <winsock2.h>
#else
#include <sys/select.h>
#include <sys/socket.h>
#include <cerrno>
#endif
#include "net/channel.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <list>

namespace {
using namespace poker::net;
using Clock = std::chrono::steady_clock;
constexpr std::size_t MaxRoutes = 32;
static_assert(FD_SETSIZE >= 2 * MaxRoutes + 1);

struct Events {
    fd_set reads{}, writes{}, errors{};
    int nfds = 0;
    Clock::time_point deadline = Clock::time_point::max();

    void Watch(std::uintptr_t fd, bool read, bool write) {
#ifndef _WIN32
        if (fd >= FD_SETSIZE) throw std::runtime_error("select descriptor limit");
        nfds = std::max(nfds, static_cast<int>(fd) + 1);
#endif
        if (read) FD_SET(fd, &reads);
        if (write) FD_SET(fd, &writes);
        FD_SET(fd, &errors);
    }

    bool Wait() {
        using namespace std::chrono;
        timeval timeout{};
        timeval* limit = nullptr;
        if (deadline != Clock::time_point::max()) {
            auto us = duration_cast<microseconds>(deadline - Clock::now()).count();
            if (us < 0) us = 0;
            timeout.tv_sec = static_cast<long>(us / 1000000);
            timeout.tv_usec = static_cast<long>(us % 1000000);
            limit = &timeout;
        }
        if (select(nfds, &reads, &writes, &errors, limit) >= 0) return true;
#ifndef _WIN32
        if (errno == EINTR) return false;
#endif
        throw std::runtime_error("gateway select failed");
    }
};

struct Route {
    Channel front;
    Channel back;
    bool connecting = true;
    Clock::time_point expires = Clock::now() + std::chrono::seconds(3);

    Route(Socket client, int backend)
        : front(std::move(client)), back(Socket::BeginConnect(backend)) {}

    void Watch(Events& e) const {
        e.Watch(front.Handle(), true, front.WantsWrite());
        e.Watch(back.Handle(), !connecting, connecting || back.WantsWrite());
        if (connecting) e.deadline = std::min(e.deadline, expires);
    }

    bool Pump(Events& e) {
        auto a = front.Handle();
        auto b = back.Handle();
        if (FD_ISSET(a, &e.errors)) return false;
        if (connecting) {
            if (Clock::now() >= expires) return false;
            if (FD_ISSET(b, &e.writes) || FD_ISSET(b, &e.errors)) {
                int error = 0;
#ifdef _WIN32
                int length = sizeof(error);
#else
                socklen_t length = sizeof(error);
#endif
                if (getsockopt(b, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                               &length) != 0 || error) return false;
                connecting = false;
            }
        }
        if (FD_ISSET(b, &e.errors)) return false;
        if (FD_ISSET(a, &e.writes)) front.Flush();
        if (!connecting && FD_ISSET(b, &e.writes)) back.Flush();
        if (FD_ISSET(a, &e.reads))
            for (const auto& m : front.Read()) back.Queue(m);
        if (FD_ISSET(b, &e.reads))
            for (const auto& m : back.Read()) front.Queue(m);
        return true;
    }
};
} // namespace

int main(int argc, char** argv) try {
    Runtime runtime;
    int port = argc > 1 ? Port(argv[1]) : 9001;
    int backend = argc > 2 ? Port(argv[2]) : 9002;
    if (port == backend) throw std::invalid_argument("ports must differ");
    auto listener = Socket::Listen(port);
    std::list<Route> routes;
    std::cout << "conn_svr 127.0.0.1:" << port << " -> " << backend << std::endl;
    for (;;) {
        Events events;
        events.Watch(listener.Handle(), true, false);
        for (const auto& route : routes) route.Watch(events);
        if (!events.Wait()) continue;
        routes.remove_if([&](Route& route) {
            try { return !route.Pump(events); }
            catch (const std::exception&) { return true; }
        });
        if (FD_ISSET(listener.Handle(), &events.reads)) {
            if (auto peer = listener.Accept(); peer && routes.size() < MaxRoutes) {
                try { routes.emplace_back(std::move(peer), backend); }
                catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
            }
        }
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
