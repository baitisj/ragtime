#ifndef RAGTIME_CONTROL_SOCKET_H
#define RAGTIME_CONTROL_SOCKET_H

#include <atomic>
#include <functional>
#include <string>
#include <thread>

class wxEvtHandler;

// A local control socket for ragtimectl (Unix only): one command line in,
// one JSON line out, per connection. The listener thread hands each line to
// the GUI thread with CallAfter and waits for its answer, so the handler
// runs exactly where the menus' own handlers run. The socket is a Unix
// domain socket made 0600, never a TCP port: nothing on the LAN can key
// the rig through it.
class ControlSocket
{
public:
    using Handler = std::function<std::string(const std::string& line)>;

    ControlSocket(wxEvtHandler* owner, Handler handler);
    ~ControlSocket();
    ControlSocket(const ControlSocket&) = delete;
    ControlSocket& operator=(const ControlSocket&) = delete;

    // Starts listening at path; false (with why) if it can't.
    bool start(const std::string& path, std::string& why);
    const std::string& path() const { return path_; }

    // The default path: $XDG_RUNTIME_DIR/ragtime.sock, else
    // ~/.local/state/ragtime.sock.
    static std::string defaultPath();

private:
    void run();
    void serve(int fd);

    wxEvtHandler* owner_;
    Handler handler_;
    std::string path_;
    int listen_ = -1;
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

#endif
