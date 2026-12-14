#include "client/terminal.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

namespace poker::client {
using net::Json;
Json Command(const std::string& input, const std::string& turn, int seq) {
    std::istringstream args(input);
    std::string type;
    args >> type;
    auto data = Json::object();
    if (type == "login") {
        std::string name;
        std::getline(args >> std::ws, name);
        data["name"] = name;
    }
    else if (type == "bet_to" || type == "raise_to") {
        std::int64_t amount;
        if (!(args >> amount)) throw std::invalid_argument("expected integer target");
        data = {{"turn_id", turn}, {"action", {{"kind", type}, {"target_total", amount}}}};
        type = "action";
    } else if (type.size() > 1 && type[0] == 'a' && type[1] >= '0' && type[1] <= '9') {
        data = {{"turn_id", turn}, {"action_id", type}};
        type = "action";
    }
    return {{"v", 1}, {"request_id", std::to_string(seq)}, {"type", type}, {"data", data}};
}
} // namespace poker::client

using poker::client::Command;

int main(int argc, char** argv) try {
    poker::net::Runtime runtime;
    int port = argc > 2 ? poker::net::Port(argv[2]) : 9001;
    poker::net::Channel channel(poker::net::Socket::Connect(port));
    int seq = 0;
    channel.Queue(Command(std::string("login ") + (argc > 1 ? argv[1] : "Player"), "", ++seq));
    channel.Queue(Command("join_table", "", ++seq));
    if (poker::client::RunTerminal(channel, seq)) return 0;
    std::string turn;
    std::mutex mutex;
    std::atomic<bool> running{true};
    std::cout << "start | a1, a2, ... | bet_to N | raise_to N | get_state | sit_out | "
                 "sit_in | rebuy | leave_table | join_table | ping | quit\n" << std::flush;
    std::thread io([&] {
        try {
            while (running) {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    channel.Flush();
                    for (const auto& message : channel.Read()) {
                        if (message.contains("data") && message.at("data").contains("players")) {
                            const auto& view = message.at("data");
                            turn = view.value("turn_id", "");
                        }
                        std::cout << message.dump() << std::endl;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        } catch (const std::exception& e) {
            std::cerr << e.what() << ". Press Enter to exit.\n";
            running = false;
        }
    });
    std::string input;
    while (running && std::getline(std::cin, input) && input != "quit") {
        if (input.empty()) continue;
        try {
            std::lock_guard<std::mutex> lock(mutex);
            channel.Queue(Command(input, turn, ++seq));
        } catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
    }
    running = false;
    io.join();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
