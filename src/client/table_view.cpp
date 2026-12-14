#include "client/table_view.h"

#include <algorithm>
#include <sstream>
#include <vector>

namespace poker::client {
using common::Json;
using std::string;
using std::to_string;

void Countdown::Update(const Json& v, std::int64_t now) {
    if (!v.contains("remaining_ms") || v.at("acting_seat") == -1) {
        key_.clear();
        return;
    }
    auto key = Json::array({v.at("instance"), v.at("hand_id"), v.value("action_seq", 0),
                            v.at("acting_seat")}).dump();
    auto remaining = std::clamp<std::int64_t>(v.at("remaining_ms").get<std::int64_t>(), 0, 2147483647);
    deadline_ = key == key_ ? std::min(deadline_, now + remaining) : now + remaining;
    key_ = std::move(key);
}

int Countdown::Seconds(std::int64_t now) const {
    if (key_.empty()) return -1;
    return static_cast<int>((std::max<std::int64_t>(0, deadline_ - now) + 999) / 1000);
}

namespace {
string Center(string text, int width) {
    if (static_cast<int>(text.size()) >= width) return text;
    int gap = width - static_cast<int>(text.size());
    return string(gap / 2, ' ') + text + string(gap - gap / 2, ' ');
}

string Cards(const Json& cards, std::size_t count, bool color) {
    string out;
    for (std::size_t i = 0; i < count; ++i) {
        if (i) out += ' ';
        if (i >= cards.size()) {
            out += count == 5 ? "[  ]" : "[##]";
            continue;
        }
        auto card = cards.at(i).get<string>();
        if (!color || card.size() != 2) {
            out += "[" + card + "]";
            continue;
        }
        string suit;
        switch (card[1]) {
        case 'h': suit = u8"♥"; break;
        case 'd': suit = u8"♦"; break;
        case 'c': suit = u8"♣"; break;
        default: suit = u8"♠"; break;
        }
        out += (card[1] == 'h' || card[1] == 'd') ? "\033[97;41m" : "\033[30;107m";
        out += "[" + card.substr(0, 1) + suit + "]\033[0m";
    }
    return out;
}

string Paint(const string& text, const char* style, bool color) {
    return color ? string(style) + text + "\033[0m" : text;
}

string Seat(const Json& v, int seat, int row, int width, bool color) {
    const auto& p = v.at("players").at(seat);
    bool active = v.at("acting_seat") == seat;
    bool hero = v.value("your_seat", -1) == seat;
    bool empty = p.at("id") == 0;
    string text;
    if (row == 0) {
        text = string(active ? "> " : "") + "S" + to_string(seat);
        if (hero) text += " YOU";
        if (empty) text += " empty";
        else {
            if (v.at("button") == seat) text += " D";
            if (v.value("small_blind_seat", -1) == seat) text += " SB";
            if (v.value("big_blind_seat", -1) == seat) text += " BB";
            text += " $" + p.at("stack").dump();
        }
    } else if (!empty) {
        if (p.at("sitting_out") == true) text = "SITTING OUT";
        else if (p.at("folded") == true) text = "FOLDED";
        else if (v.at("hand_id") != 0) {
            auto suffix = p.at("all_in") == true ? " ALL IN" : " +" + p.at("committed").dump();
            // Two bracketed cards plus one space occupy nine visible columns.
            int pad = std::max(0, width - 9 - static_cast<int>(suffix.size()));
            return string(pad / 2, ' ') + Cards(p.at("hole_cards"), 2, color) +
                   suffix + string(pad - pad / 2, ' ');
        }
    }
    text = Center(text, width);
    if (active) return Paint(text, "\033[30;103m", color);
    if (hero) return Paint(text, "\033[1;96m", color);
    return text;
}
} // namespace

string Render(const Json& v, int seconds, int width, bool color) {
    std::ostringstream out;
    int hero = v.value("your_seat", 0);
    int col = std::clamp((width - 2) / 3, 22, 34);
    int span = col * 3;
    auto seat = [&](int offset, int row) {
        return Seat(v, (hero + offset) % 6, row, col, color);
    };
    string heading = " HOLD'EM   #" + v.at("hand_id").dump() + "   " +
                     v.at("street").get<string>() + "   POT $" + v.at("pot").dump();
    out << Paint(heading, "\033[1;96m", color) << '\n';
    if (seconds >= 0) {
        string who = v.contains("turn_id") ? " YOUR TURN" : " Acting: S" + v.at("acting_seat").dump();
        out << Paint(who + "   " + to_string(seconds) + "s" +
                     (seconds == 0 ? "   awaiting server" : ""),
                     seconds <= 5 ? "\033[1;91m" : "\033[1;93m", color) << '\n';
    } else out << (v.at("hand_id") == 0 ? " Waiting for start" : " Hand complete") << '\n';

    auto board = Cards(v.at("board"), 5, color);
    if (width >= 80) {
        for (int row : {0, 1}) out << string(col, ' ') << seat(3, row) << '\n';
        for (int row : {0, 1})
            out << seat(2, row) << Paint(row ? Center("BOARD", col) : "." + string(col-2, '-') + ".",
                                        "\033[32m", color) << seat(4, row) << '\n';
        out << string((span - 24) / 2, ' ') << board << '\n';
        for (int row : {0, 1})
            out << seat(1, row) << Paint(row ? "'" + string(col-2, '-') + "'" :
                Center("Pot  $" + v.at("pot").dump(), col), "\033[92m", color) << seat(5, row) << '\n';
        for (int row : {0, 1}) out << string(col, ' ') << seat(0, row) << '\n';
    } else {
        out << board << '\n';
        for (int i = 0; i < 6; ++i) out << seat(i, 0) << seat(i, 1) << '\n';
    }
    if (v.contains("payouts")) {
        out << " Payouts";
        for (const auto& pay : v.at("payouts")) {
            for (const auto& p : v.at("players")) {
                if (p.at("id") == pay.at("id"))
                    out << "  S" << p.at("seat") << " +$" << pay.at("won") << " refund $" << pay.at("refund");
            }
        }
        out << '\n';
    }
    int used = 0;
    for (const auto& c : v.at("legal_actions")) {
        auto item = " [" + c.at("action_id").get<string>() + "] " + c.at("kind").get<string>();
        if (c.at("amount") != 0)
            item += " " + (c.at("kind") == "call" ? c.at("amount") : c.at("target_total")).dump();
        if (used && used + static_cast<int>(item.size()) >= width) {
            out << '\n';
            used = 0;
        }
        out << Paint(item, "\033[96m", color);
        used += static_cast<int>(item.size());
    }
    if (used) out << '\n';
    return out.str();
}
} // namespace poker::client
