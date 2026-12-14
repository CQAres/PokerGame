#include "net/channel.h"
#include "server/dispatcher.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <list>
#include <thread>

namespace {
using namespace poker;
using namespace std::chrono;

std::int64_t Now() {
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

struct Peer : server::Session {
    net::Channel channel;
    bool closed = false;

    Peer(net::Socket socket, std::uint64_t player) : Session{player, {}}, channel(std::move(socket)) {}
};

class Server {
public:
    Server(int port, const char* path, int timeout)
        : listener_(net::Socket::Listen(port)), archive_(path, std::ios::app),
          game_(archive_, "local-" + std::to_string(system_clock::now().time_since_epoch().count()), timeout),
          dispatcher_(game_) {
        archive_.exceptions(std::ios::badbit | std::ios::failbit);
    }

    void Run() {
        for (;;) {
            if (auto socket = listener_.Accept(); socket && peers_.size() < 32)
                peers_.emplace_back(std::move(socket), next_id_++);
            for (auto& peer : peers_) {
                if (peer.closed) continue;
                try {
                    for (const auto& message : peer.channel.Read())
                        peer.channel.Queue(dispatcher_.Reply(peer, message, Now()));
                    peer.channel.Flush();
                } catch (const std::exception&) {
                    peer.closed = true;
                }
            }
            peers_.remove_if([this](const Peer& peer) {
                if (peer.closed) game_.Disconnect(peer.id);
                return peer.closed;
            });
            game_.Tick(Now());
            if (published_ != game_.State().state_version) {
                published_ = game_.State().state_version;
                for (auto& peer : peers_) {
                    if (peer.name.empty()) continue;
                    try {
                        peer.channel.Queue({{"v", 1}, {"type", "snapshot"}, {"data", game_.View(peer.id, Now())}});
                    } catch (const std::exception&) { peer.closed = true; }
                }
            }
            std::this_thread::sleep_for(milliseconds(5));
        }
    }

private:
    net::Socket listener_;
    std::ofstream archive_;
    server::Scheduler game_;
    server::Dispatcher dispatcher_;
    std::list<Peer> peers_;
    std::uint64_t next_id_ = 100;
    std::uint64_t published_ = 0;
};
} // namespace

int main(int argc, char** argv) try {
    poker::net::Runtime runtime;
    int port = argc > 1 ? poker::net::Port(argv[1]) : 9002;
    int timeout = argc > 3 ? std::stoi(argv[3]) : 60000;
    Server server(port, argc > 2 ? argv[2] : "hands.jsonl", timeout);
    std::cout << "poker_svr 127.0.0.1:" << port << std::endl;
    server.Run();
} catch (const poker::common::Error& e) {
    std::cerr << e.message << '\n';
    return 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
