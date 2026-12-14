#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "common/json.h"

namespace poker::net {
using common::Json;
inline constexpr std::size_t MaxBody = 1u << 20;
std::string Encode(const Json& value);
int Port(const char* value);

class Decoder {
public:
    std::vector<Json> Feed(std::string_view bytes);
private:
    std::string buffer_;
};

class Runtime {
public:
    Runtime();
    ~Runtime();
};

class Socket {
public:
    explicit Socket(std::uintptr_t handle);
    Socket(Socket&& other) noexcept;
    Socket(const Socket&) = delete;
    ~Socket();
    static Socket Listen(int port);
    static Socket Connect(int port);
    static Socket BeginConnect(int port);
    // Nonblocking. No pending connection returns an invalid socket.
    Socket Accept() const;
    explicit operator bool() const;
    std::uintptr_t Handle() const { return handle_; }
private:
    std::uintptr_t handle_;
};

// One bounded read and write per event loop iteration.
class Channel {
public:
    explicit Channel(Socket socket) : socket_(std::move(socket)) {}
    void Queue(const Json& message);
    void Flush();
    bool WantsWrite() const { return !outgoing_.empty(); }
    std::uintptr_t Handle() const { return socket_.Handle(); }
    std::vector<Json> Read();
private:
    Socket socket_;
    Decoder decoder_;
    std::string outgoing_;
};
} // namespace poker::net
