#include "Platform/Socket.h"
#include <utility>

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <mutex>
#else
  #include <arpa/inet.h>
  #include <cerrno>
  #include <fcntl.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace {

#if defined(_WIN32)
using Native = SOCKET;
constexpr Native kNativeInvalid = INVALID_SOCKET;
bool startup() {
    static std::once_flag once;
    static bool ok = false;
    std::call_once(once, [] {
        WSADATA data;
        ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    });
    return ok;
}
void closeNative(Native s) { closesocket(s); }
bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool setNonBlocking(Native s) {
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
}
#else
using Native = int;
constexpr Native kNativeInvalid = -1;
bool startup() { return true; }
void closeNative(Native s) { ::close(s); }
bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool setNonBlocking(Native s) {
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

Native native(std::intptr_t handle) { return static_cast<Native>(handle); }

// Kopan karşı uca yazmak süreci SIGPIPE ile düşürmesin; küçük mesajlar beklemesin.
void configure(Native s) {
    int one = 1;
#if defined(__APPLE__)
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
}

sockaddr_in loopback(int port) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<unsigned short>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return address;
}

} // namespace

LocalSocket::~LocalSocket() { close(); }

LocalSocket::LocalSocket(LocalSocket&& other) noexcept
    : m_handle(std::exchange(other.m_handle, kInvalid)), m_port(other.m_port) {}

LocalSocket& LocalSocket::operator=(LocalSocket&& other) noexcept {
    if (this != &other) {
        close();
        m_handle = std::exchange(other.m_handle, kInvalid);
        m_port = other.m_port;
    }
    return *this;
}

void LocalSocket::close() {
    if (valid()) closeNative(native(m_handle));
    m_handle = kInvalid;
}

bool LocalSocket::listen(int port) {
    close();
    if (!startup()) return false;
    const Native s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNativeInvalid) return false;
    sockaddr_in address = loopback(port);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 || ::listen(s, 4) != 0 ||
        !setNonBlocking(s)) {
        closeNative(s);
        return false;
    }
    socklen_t length = sizeof(address);
    getsockname(s, reinterpret_cast<sockaddr*>(&address), &length);
    m_port = ntohs(address.sin_port);
    m_handle = static_cast<std::intptr_t>(s);
    return true;
}

LocalSocket LocalSocket::accept() {
    if (!valid()) return {};
    const Native s = ::accept(native(m_handle), nullptr, nullptr);
    if (s == kNativeInvalid) return {};
    if (!setNonBlocking(s)) {
        closeNative(s);
        return {};
    }
    configure(s);
    LocalSocket client(static_cast<std::intptr_t>(s));
    client.m_port = m_port;
    return client;
}

bool LocalSocket::connect(int port) {
    close();
    if (!startup() || port <= 0 || port > 65535) return false;
    const Native s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNativeInvalid) return false;
    const sockaddr_in address = loopback(port);
    if (::connect(s, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 || !setNonBlocking(s)) {
        closeNative(s);
        return false;
    }
    configure(s);
    m_handle = static_cast<std::intptr_t>(s);
    m_port = port;
    return true;
}

long LocalSocket::send(const char* data, std::size_t size) {
    if (!valid()) return -1;
    if (size == 0) return 0;
#if defined(__linux__)
    const int flags = MSG_NOSIGNAL;
#else
    const int flags = 0;
#endif
    const auto sent = ::send(native(m_handle), data, static_cast<int>(size), flags);
    if (sent >= 0) return static_cast<long>(sent);
    return wouldBlock() ? 0 : -1;
}

long LocalSocket::receive(char* buffer, std::size_t size) {
    if (!valid()) return -1;
    const auto got = ::recv(native(m_handle), buffer, static_cast<int>(size), 0);
    if (got > 0) return static_cast<long>(got);
    if (got == 0) return -1;   // karşı uç kapattı
    return wouldBlock() ? 0 : -1;
}
