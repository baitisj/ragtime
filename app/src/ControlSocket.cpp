#include "ControlSocket.h"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <future>
#include <memory>

#include <wx/event.h>

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#ifndef _WIN32
namespace
{
// A Unix stream socket that does not leak into child processes (plugins).
// macOS has no SOCK_CLOEXEC or accept4, so set the flag after the fact there.
[[maybe_unused]] int cloexec(int fd)
{
    if (fd >= 0) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

int unixSocket()
{
#ifdef SOCK_CLOEXEC
    return ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
#else
    return cloexec(::socket(AF_UNIX, SOCK_STREAM, 0));
#endif
}

int acceptOne(int listenFd)
{
#ifdef __linux__
    return ::accept4(listenFd, nullptr, nullptr, SOCK_CLOEXEC);
#else
    int fd = cloexec(::accept(listenFd, nullptr, nullptr));
#ifdef SO_NOSIGPIPE
    // A client that hangs up early must not kill Ragtime with SIGPIPE.
    int one = 1;
    if (fd >= 0) ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    return fd;
#endif
}

// Write without SIGPIPE: MSG_NOSIGNAL on Linux, SO_NOSIGPIPE elsewhere.
ssize_t sendSome(int fd, const char* p, size_t n)
{
#ifdef MSG_NOSIGNAL
    return ::send(fd, p, n, MSG_NOSIGNAL);
#else
    return ::send(fd, p, n, 0);
#endif
}
}  // namespace
#endif

ControlSocket::ControlSocket(wxEvtHandler* owner, Handler handler) : owner_(owner), handler_(std::move(handler))
{
}

ControlSocket::~ControlSocket()
{
    stopping_ = true;
#ifndef _WIN32
    if (listen_ >= 0) ::shutdown(listen_, SHUT_RDWR);
    if (thread_.joinable()) thread_.join();
    if (listen_ >= 0) ::close(listen_);
    if (!path_.empty()) ::unlink(path_.c_str());
#endif
}

std::string ControlSocket::defaultPath()
{
    if (const char* run = std::getenv("XDG_RUNTIME_DIR"); run && *run) return std::string(run) + "/ragtime.sock";
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.local/state/ragtime.sock";
}

bool ControlSocket::start(const std::string& path, std::string& why)
{
#ifdef _WIN32
    (void)path;
    why = "the control socket is Unix only";
    return false;
#else
    sockaddr_un addr{};
    if (path.size() >= sizeof(addr.sun_path))
    {
        why = "socket path too long";
        return false;
    }
    int fd = unixSocket();
    if (fd < 0)
    {
        why = std::strerror(errno);
        return false;
    }
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    // A socket left by a Ragtime that crashed: take it over, unless one
    // still answers there (a second Ragtime).
    int probe = unixSocket();
    if (probe >= 0)
    {
        bool live = ::connect(probe, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
        ::close(probe);
        if (live)
        {
            ::close(fd);
            why = "another Ragtime already listens at " + path;
            return false;
        }
    }
    // The folder may not exist yet (~/.local/state on a Mac): make it, for
    // this user only.
    for (size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1))
        ::mkdir(path.substr(0, slash).c_str(), 0700);
    ::unlink(path.c_str());
    mode_t old = ::umask(0177);
    int bound = ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    ::umask(old);
    if (bound != 0 || ::listen(fd, 4) != 0)
    {
        why = std::strerror(errno);
        ::close(fd);
        return false;
    }
    ::chmod(path.c_str(), 0600);
    listen_ = fd;
    path_ = path;
    thread_ = std::thread([this] { run(); });
    return true;
#endif
}

void ControlSocket::run()
{
#ifndef _WIN32
    while (!stopping_)
    {
        // Wake twice a second to see stopping_: shutdown() on a listening
        // socket does not wake accept() on macOS.
        pollfd lp{listen_, POLLIN, 0};
        int ready = ::poll(&lp, 1, 500);
        if (ready == 0) continue;
        if (ready < 0)
        {
            if (errno == EINTR) continue;
            return;
        }
        int fd = acceptOne(listen_);
        if (fd < 0)
        {
            if (stopping_) return;
            if (errno == EINTR) continue;
            return;
        }
        serve(fd);
        ::close(fd);
    }
#endif
}

void ControlSocket::serve(int fd)
{
#ifndef _WIN32
    // Only our own user: the socket's 0600 says so already, and the peer's
    // credentials say it again.
#ifdef __linux__
    ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 || cred.uid != ::getuid()) return;
#else
    uid_t uid = 0;
    gid_t gid = 0;
    if (::getpeereid(fd, &uid, &gid) != 0 || uid != ::getuid()) return;
#endif

    std::string line;
    char buf[1024];
    while (line.find('\n') == std::string::npos && line.size() < 65536)
    {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, 5000) <= 0) break;
        ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n <= 0) break;
        line.append(buf, static_cast<size_t>(n));
    }
    if (auto nl = line.find('\n'); nl != std::string::npos) line.resize(nl);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) return;

    // The GUI thread answers; a frame going away never answers, so wait a
    // while only.
    auto answer = std::make_shared<std::promise<std::string>>();
    std::future<std::string> reply = answer->get_future();
    Handler handler = handler_;
    owner_->CallAfter([answer, handler, line] {
        try
        {
            answer->set_value(handler(line));
        }
        catch (const std::exception& e)
        {
            answer->set_value(std::string("{\"ok\":false,\"error\":\"") + e.what() + "\"}");
        }
    });
    std::string out;
    if (reply.wait_for(std::chrono::seconds(10)) == std::future_status::ready)
        out = reply.get();
    else
        out = "{\"ok\":false,\"error\":\"Ragtime didn't answer in 10 s\"}";
    out += '\n';
    const char* p = out.data();
    size_t left = out.size();
    while (left > 0)
    {
        ssize_t n = sendSome(fd, p, left);
        if (n <= 0) break;
        p += n;
        left -= static_cast<size_t>(n);
    }
#else
    (void)fd;
#endif
}
