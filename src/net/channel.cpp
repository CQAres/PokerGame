#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#endif

#include "net/channel.h"
#include <charconv>
#include <stdexcept>
#include <utility>

namespace poker::net {
namespace {
#ifdef _WIN32
using Native = SOCKET;
constexpr Native Invalid = INVALID_SOCKET;
void Close(Native fd) { closesocket(fd); }
bool Again() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool Nonblocking(Native fd) {
    u_long mode = 1;
    return ioctlsocket(fd, FIONBIO, &mode) == 0;
}
#else
using Native = int;
constexpr Native Invalid = -1;
void Close(Native fd) { close(fd); }
bool Again() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool Nonblocking(Native fd) { return fcntl(fd, F_SETFL, O_NONBLOCK) == 0; }
#endif

sockaddr_in Address(int port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<std::uint16_t>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return addr;
}
} // namespace

int Port(const char* value) {
    int port = 0;
    const auto end = value + std::char_traits<char>::length(value);
    auto result = std::from_chars(value, end, port);
    if (result.ec != std::errc{} || result.ptr != end || port < 1 || port > 65535)
        throw std::invalid_argument("expected port 1..65535");
    return port;
}

std::string Encode(const Json& value) {
    if (!value.is_object()) throw std::invalid_argument("expected JSON object");
    auto body = value.dump();
    if (body.size() > MaxBody) throw std::length_error("frame too large");
    auto size = htonl(static_cast<std::uint32_t>(body.size()));
    return std::string(reinterpret_cast<const char*>(&size), sizeof(size)) + body;
}

std::vector<Json> Decoder::Feed(std::string_view bytes) {
    buffer_.append(bytes);
    std::vector<Json> out;
    std::size_t offset = 0;
    while (buffer_.size() - offset >= 4) {
        std::uint32_t size = 0;
        for (int i = 0; i < 4; ++i)
            size = (size << 8) | static_cast<unsigned char>(buffer_[offset + i]);
        if (!size || size > MaxBody) throw std::length_error("invalid frame length");
        if (buffer_.size() - offset < 4 + size) break;
        auto body = std::string_view(buffer_).substr(offset + 4, size);
        auto message = common::ParseJson(body);
        if (!message || !message.value().is_object()) throw std::runtime_error("invalid frame");
        out.push_back(std::move(message).value());
        offset += 4 + size;
    }
    buffer_.erase(0, offset);
    return out;
}

Runtime::Runtime() {
#ifdef _WIN32
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("WSAStartup failed");
#endif
}
Runtime::~Runtime() {
#ifdef _WIN32
    WSACleanup();
#endif
}

Socket::Socket(std::uintptr_t handle) : handle_(handle) {}
Socket::Socket(Socket&& other) noexcept : handle_(std::exchange(other.handle_, Invalid)) {}
Socket::operator bool() const { return handle_ != static_cast<std::uintptr_t>(Invalid); }
Socket::~Socket() { if (*this) Close(handle_); }

Socket Socket::Listen(int port) {
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    auto addr = Address(port);
    if (!listener || bind(listener.Handle(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) ||
        listen(listener.Handle(), 16) || !Nonblocking(listener.Handle()))
        throw std::runtime_error("cannot listen on loopback port " + std::to_string(port));
    return listener;
}

Socket Socket::Connect(int port) {
    Socket peer(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    auto addr = Address(port);
    if (!peer || connect(peer.Handle(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) ||
        !Nonblocking(peer.Handle()))
        throw std::runtime_error("cannot connect to loopback port " + std::to_string(port));
    return peer;
}

Socket Socket::BeginConnect(int port) {
    Socket peer(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    auto addr = Address(port);
    if (!peer || !Nonblocking(peer.Handle())) throw std::runtime_error("socket mode failed");
    if (connect(peer.Handle(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
#ifdef _WIN32
        if (WSAGetLastError() != WSAEWOULDBLOCK)
#else
        if (errno != EINPROGRESS)
#endif
            throw std::runtime_error("backend connect failed");
    }
    return peer;
}

Socket Socket::Accept() const {
    Socket peer(accept(handle_, nullptr, nullptr));
    if (!peer && !Again()) throw std::runtime_error("accept failed");
    if (peer && !Nonblocking(peer.Handle())) throw std::runtime_error("socket mode failed");
    return peer;
}

void Channel::Queue(const Json& message) {
    outgoing_ += Encode(message);
    if (outgoing_.size() > 2 * MaxBody + 8) throw std::length_error("slow peer");
}

void Channel::Flush() {
    if (outgoing_.empty()) return;
#ifdef _WIN32
    constexpr int flags = 0;
#else
    constexpr int flags = MSG_NOSIGNAL;
#endif
    auto n = send(socket_.Handle(), outgoing_.data(), static_cast<int>(outgoing_.size()), flags);
    if (n < 0 && Again()) return;
    if (n <= 0) throw std::runtime_error("send failed");
    outgoing_.erase(0, n);
}

std::vector<Json> Channel::Read() {
    char bytes[8192];
    auto n = recv(socket_.Handle(), bytes, sizeof(bytes), 0);
    if (n < 0 && Again()) return {};
    if (n <= 0) throw std::runtime_error("peer disconnected");
    return decoder_.Feed({bytes, static_cast<std::size_t>(n)});
}
} // namespace poker::net
