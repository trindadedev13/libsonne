#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "Process.hpp"
#include "Helper/Protocol.hpp"

namespace Sonne
{

struct RunningApp
{
    int pid = 0;
    std::string name;

    bool operator==(RunningApp const &) const = default;
};

/**
 * The process that the app is attached to: its memory, for Process, and how to choose it. All of
 * it is done by the helper, that runs as root.
 * It has to live until the program ends: the threads of the scanner use it.
 */
class Target : public Memory
{
public:
    struct State
    {
        bool busy = false;   // refresh() or attach()
        bool listed = false; // apps is the answer of the last refresh()
        std::vector<RunningApp> apps;
        RunningApp attached; // a pid of 0: none
        bool alive = false;  // it was, in the last checkAlive()
        std::string message; // the last thing that went wrong
        int messages = 0;    // how many there were
    };

    // The arguments run the helper, as root. The fixed addresses of each app are in a file of the
    // folder, if there is one.
    explicit Target(std::vector<std::string> command, std::string folder = {});

    State state() const;

    // These go on in another thread: su may be waiting for the user.
    void refresh();
    // Forgets what the scanner found, unless it is the same process.
    void attach(RunningApp const &app);
    void checkAlive();

    ssize_t read(Addr addr, void *dst, std::size_t size) override;
    ssize_t write(Addr addr, void const *src, std::size_t size) override;
    std::string maps() override;

private:
    bool start(std::string &error);
    void stop();
    // _pipe has to be locked. What the helper answered, or -EPIPE if there is none.
    std::int64_t ask(Protocol::Action, std::uint64_t address, std::uint32_t size, void const *data = nullptr);
    std::string askText(Protocol::Action);

    void work(void (Target::*what)(RunningApp const &), RunningApp const &app);
    void refreshNow(RunningApp const &);
    void attachNow(RunningApp const &app);
    void checkNow(RunningApp const &);
    void fail(std::string message);

    std::vector<std::string> const _command;
    std::string const _folder;

    std::mutex _pipe; // a question and its answer
    int _pid = -1;    // of su
    int _in = -1, _out = -1;

    mutable std::mutex _mutex;
    State _state;
};

} // namespace Sonne
