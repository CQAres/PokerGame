#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <conio.h>
#else
#include <termios.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif
#include "client/terminal.h"
#include "client/table_view.h"

#include <chrono>
#include <iostream>
#include <thread>

namespace poker::client {
namespace {
using namespace std::chrono;
std::int64_t Now() {
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

class Console {
public:
    bool Enable() {
#ifdef _WIN32
        DWORD input;
        if (!GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &input) ||
            !GetConsoleMode(output_, &mode_) ||
            !SetConsoleMode(output_, mode_ | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return false;
        codepage_ = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
#else
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
            tcgetattr(STDIN_FILENO, &original_) != 0) return false;
        auto raw = original_;
        raw.c_lflag &= ~(ECHO | ICANON | ISIG);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) != 0) return false;
#endif
        enabled_ = true;
        std::cout << "\033[?1049h\033[2J";
        return true;
    }
    ~Console() {
        if (!enabled_) return;
        std::cout << "\033[0m\033[?1049l" << std::flush;
#ifdef _WIN32
        SetConsoleOutputCP(codepage_);
        SetConsoleMode(output_, mode_);
#else
        tcsetattr(STDIN_FILENO, TCSANOW, &original_);
#endif
    }
    int Width() const {
#ifdef _WIN32
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if (GetConsoleScreenBufferInfo(output_, &info))
            return info.srWindow.Right - info.srWindow.Left + 1;
#else
        winsize size{};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0) return size.ws_col;
#endif
        return 80;
    }
    int Key() const {
#ifdef _WIN32
        if (!_kbhit()) return -1;
        int key = _getch();
        if (key == 0 || key == 224) { _getch(); return -1; }
        return key;
#else
        unsigned char key;
        return read(STDIN_FILENO, &key, 1) == 1 ? key : -1;
#endif
    }
private:
    bool enabled_ = false;
#ifdef _WIN32
    HANDLE output_ = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode_ = 0;
    UINT codepage_ = 0;
#else
    termios original_{};
#endif
};
} // namespace

bool RunTerminal(net::Channel& channel, int& sequence) {
    Console console;
    if (!console.Enable()) return false;
    common::Json view;
    Countdown clock;
    std::string input, notice = "Joining table...";
    int last_seconds = -2, width = 0;
    bool dirty = true;
    for (;;) {
        channel.Flush();
        for (const auto& m : channel.Read()) {
            if (m.contains("data") && m.at("data").contains("players")) {
                view = m.at("data");
                auto previous = clock.Key();
                clock.Update(view, Now());
                if (previous != clock.Key() && !input.empty() &&
                    (input.front() == 'a' || input.rfind("bet", 0) == 0 ||
                     input.rfind("raise", 0) == 0)) {
                    input.clear();
                    notice = "Turn changed. Check the new actions.";
                }
            } else if (m.contains("error")) {
                notice = m.at("error").at("message").get<std::string>();
            } else if (m.at("data").contains("seat")) {
                notice = "Joined seat " + m.at("data").at("seat").dump() + ". Type start to play.";
            } else notice = "OK";
            dirty = true;
        }
        for (int key = console.Key(); key >= 0; key = console.Key()) {
            dirty = true;
            if (key == 3 || key == 4) return true;
            if (key == 8 || key == 127) {
                if (!input.empty()) input.pop_back();
            } else if (key == '\r' || key == '\n') {
                if (input == "quit") return true;
                if (input.empty()) continue;
                try {
                    auto turn = view.is_object() ? view.value("turn_id", "") : "";
                    auto request = Command(input, turn, ++sequence);
                    if (request.at("type") == "action" && (turn.empty() || clock.Seconds(Now()) == 0))
                        notice = "No active decision. Wait for the next turn.";
                    else channel.Queue(request);
                } catch (const std::invalid_argument& ex) { notice = ex.what(); }
                input.clear();
            } else if (key >= 32 && key < 127 && input.size() < 64) input += static_cast<char>(key);
        }
        auto seconds = clock.Seconds(Now());
        int columns = console.Width();
        if (dirty || seconds != last_seconds || columns != width) {
            last_seconds = seconds;
            width = columns;
            dirty = false;
            std::string screen;
            if (view.is_object()) screen = Render(view, seconds, width, true);
            screen += " start | a1 ... | bet_to N | raise_to N | get_state | quit\n";
            screen += " sit_out | sit_in | rebuy | leave_table | join_table | ping\n";
            screen += " " + notice + "\n> " + input;
            // Clear the old tail of each line without clearing the entire console.
            for (std::size_t i = 0; (i = screen.find('\n', i)) != std::string::npos; i += 4)
                screen.insert(i, "\033[K");
            std::cout << "\033[H" << screen << "\033[J" << std::flush;
        }
        std::this_thread::sleep_for(milliseconds(25));
    }
}
} // namespace poker::client
