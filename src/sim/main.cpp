#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

#include "poker_table/table_service.h"

namespace {
using poker::table::TableService;

void Require(poker::common::Status result) {
    if (!result) throw std::runtime_error(result.error().message);
}

void VerifyState(const poker::core::GameState& state) {
    std::array<bool, 52> seen{};
    auto check = [&](const auto& cards) {
        for (auto card : cards) {
            auto index = poker::core::CardIndex(card);
            if (index < 0 || seen.at(index)) throw std::runtime_error("invalid or repeated card");
            seen[index] = true;
        }
    };
    check(state.board);
    check(state.burn_cards);
    auto total = state.TotalPot();
    for (const auto& p : state.players) {
        check(p.hole_cards);
        if (p.stack < 0 || p.committed_hand < 0) throw std::runtime_error("negative stack");
        total += p.stack;
    }
    if (total != 6000) throw std::runtime_error("chips not conserved");
}

void Simulate(int count, std::uint64_t seed, std::ostream* output) {
    using namespace poker::core;
    Rng deals(seed);
    Rng decisions(seed ^ 0x9e3779b97f4a7c15ULL);
    for (int i = 0; i < count; ++i) {
        const auto hand_seed = deals.Next();
        try {
            TableConfig config;
            config.first_button_seat = i % config.seat_count;
            config.seed = 1; // Explicit hand seeds bypass the session stream.
            TableService table(config, "sim/" + std::to_string(i));
            for (int seat = 0; seat < config.seat_count; ++seat) {
                auto bot = seat == 0 ? PlayerType::Rule : PlayerType::Random;
                Require(table.Seat(seat, seat + 1, bot));
            }
            Require(table.Start(0, hand_seed));
            const auto& state = table.Engine().State();
            VerifyState(state);
            while (table.Pending()) {
                if (state.action_seq >= 10000) throw std::runtime_error("action limit reached");
                Require(table.PlayBot(decisions, state.action_seq + 1));
                VerifyState(state);
            }
            const auto& result = table.Engine().LastResult();
            if (result.layout.total_committed != result.settlement.total_awarded +
                                                 result.settlement.total_refunded)
                throw std::runtime_error("settlement imbalance");
            Require(poker::table::Replay(table.History()));
            if (output) *output << table.History().dump() << '\n';
        } catch (const std::exception& ex) {
            throw std::runtime_error("hand " + std::to_string(i + 1) + " seed " +
                                     std::to_string(hand_seed) + ": " + ex.what());
        }
    }
    std::cout << "Verified " << count << " hands, seed " << seed << '\n';
}

void ReplayFile(const char* path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("cannot open history");
    std::string line;
    std::size_t count = 0;
    while (std::getline(file, line)) {
        ++count;
        auto history = poker::common::ParseJson(line);
        auto status = history ? poker::table::Replay(history.value())
                              : poker::common::Status(history.error());
        if (!status) throw std::runtime_error("line " + std::to_string(count) +
                                              ": " + status.error().message);
    }
    if (!file.eof() || !count) throw std::runtime_error("empty or unreadable history");
    std::cout << "Replayed " << count << " hands\n";
}

template <typename T>
T Number(std::string_view text) {
    T value{};
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) throw std::invalid_argument("bad number");
    return value;
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--replay") {
            ReplayFile(argv[2]);
            return 0;
        }
        if (argc > 4) throw std::invalid_argument("usage: poker_sim [hands [seed [file.jsonl]]]");
        const int count = argc > 1 ? Number<int>(argv[1]) : 10000;
        if (count < 1) throw std::invalid_argument("positive hand count required");
        const auto seed = argc > 2 ? Number<std::uint64_t>(argv[2]) : 20261214;
        std::ofstream output;
        if (argc == 4) {
            output.exceptions(std::ios::badbit | std::ios::failbit);
            output.open(argv[3], std::ios::app);
        }
        Simulate(count, seed, argc == 4 ? &output : nullptr);
        if (output.is_open()) output.close();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
