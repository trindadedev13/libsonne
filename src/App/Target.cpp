#include "Target.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <sstream>
#include <sys/wait.h>
#include <thread>
#include <utility>

#include "Scanner.hpp"

namespace Sonne
{

using Protocol::Action;

Target::Target(std::vector<std::string> command, std::string folder)
    : _command{std::move(command)},
      _folder{std::move(folder)}
{
    signal(SIGPIPE, SIG_IGN); // the helper may end
}

Target::State Target::state() const
{
    std::lock_guard const lock{_mutex};
    return _state;
}

/* ---- the helper ---- */

bool Target::start(std::string &error)
{
    if (_pid > 0)
        return true;

    // before fork(): after it nothing can be allocated
    std::vector<char *> arguments;
    for (auto const &argument : _command)
        arguments.push_back(const_cast<char *>(argument.c_str()));
    arguments.push_back(nullptr);

    int in[2], out[2];
    if (pipe2(in, O_CLOEXEC) != 0)
    {
        error = std::strerror(errno);
        return false;
    }
    if (pipe2(out, O_CLOEXEC) != 0)
    {
        error = std::strerror(errno);
        close(in[0]);
        close(in[1]);
        return false;
    }
    fcntl(out[0], F_SETPIPE_SZ, 1 << 20); // faster scans; it is fine without it

    _pid = fork();
    if (_pid == 0)
    {
        dup2(in[0], STDIN_FILENO);
        dup2(out[1], STDOUT_FILENO);
        dup2(out[1], STDERR_FILENO); // why su refused
        execvp(arguments[0], arguments.data());
        _exit(127);
    }
    close(in[0]);
    close(out[1]);
    _in = in[1];
    _out = out[0];
    if (_pid < 0)
    {
        error = std::strerror(errno);
        stop();
        return false;
    }

    std::string said;
    for (char c; said.size() < 4096 && Protocol::readAll(_out, &c, 1);)
    {
        said += c;
        if (said.ends_with(Protocol::Hello))
            return true;
    }
    error = said.empty() ? "su is not installed, or refused." : said.substr(0, said.find('\n'));
    stop();
    return false;
}

void Target::stop()
{
    close(std::exchange(_in, -1));
    close(std::exchange(_out, -1));
    if (_pid > 0)
    {
        kill(_pid, SIGKILL); // it may be running as root, and then it ends by itself
        waitpid(_pid, nullptr, 0);
    }
    _pid = -1;
}

std::int64_t Target::ask(Action action, std::uint64_t address, std::uint32_t size, void const *data)
{
    Protocol::Request const request{action, size, address};
    std::int64_t result = 0;
    if (_pid <= 0)
        return -EPIPE;
    if (Protocol::writeAll(_in, &request, sizeof request) &&
        (!data || Protocol::writeAll(_in, data, size)) &&
        Protocol::readAll(_out, &result, sizeof result))
        return result;
    stop();
    return -EPIPE;
}

std::string Target::askText(Action action)
{
    auto const size = ask(action, 0, 0);
    if (size <= 0)
        return {};
    std::string text(static_cast<std::size_t>(size), '\0');
    if (Protocol::readAll(_out, text.data(), text.size()))
        return text;
    stop();
    return {};
}

/* ---- the memory ---- */

ssize_t Target::read(Addr addr, void *dst, std::size_t size)
{
    std::lock_guard const lock{_pipe};
    auto const wanted = static_cast<std::uint32_t>(std::min<std::size_t>(size, Protocol::MaxSize));
    auto const got = ask(Action::Read, addr, wanted);
    if (got > 0 && !Protocol::readAll(_out, dst, static_cast<std::size_t>(got)))
    {
        stop();
        errno = EPIPE;
        return -1;
    }
    if (got < 0)
        errno = static_cast<int>(-got);
    return got < 0 ? -1 : static_cast<ssize_t>(got);
}

ssize_t Target::write(Addr addr, void const *src, std::size_t size)
{
    std::lock_guard const lock{_pipe};
    auto const wanted = static_cast<std::uint32_t>(std::min<std::size_t>(size, Protocol::MaxSize));
    auto const put = ask(Action::Write, addr, wanted, src);
    if (put < 0)
        errno = static_cast<int>(-put);
    return put < 0 ? -1 : static_cast<ssize_t>(put);
}

std::string Target::maps()
{
    std::lock_guard const lock{_pipe};
    return askText(Action::Maps);
}

/* ---- choosing it ---- */

void Target::work(void (Target::*what)(RunningApp const &), RunningApp const &app)
{
    {
        std::lock_guard const lock{_mutex};
        if (_state.busy)
            return;
        _state.busy = true;
    }
    std::thread{[this, what, app]
                {
                    (this->*what)(app);
                    std::lock_guard const lock{_mutex};
                    _state.busy = false;
                }}
        .detach();
}

void Target::fail(std::string message)
{
    std::lock_guard const lock{_mutex};
    _state.message = std::move(message);
    ++_state.messages;
}

void Target::refresh()
{
    work(&Target::refreshNow, {});
}

void Target::attach(RunningApp const &app)
{
    work(&Target::attachNow, app);
}

void Target::checkAlive()
{
    std::thread{&Target::checkNow, this, RunningApp{}}.detach();
}

void Target::refreshNow(RunningApp const &)
{
    std::string error;
    std::string text;
    bool started = false, isNew = false;
    {
        std::lock_guard const lock{_pipe};
        isNew = _pid <= 0;
        started = start(error);
        if (started)
            text = askText(Action::List);
    }

    std::vector<RunningApp> apps;
    std::istringstream lines{text};
    for (std::string line; std::getline(lines, line);)
    {
        auto const tab = line.find('\t');
        int const pid = std::atoi(line.c_str());
        // not itself
        if (pid > 0 && pid != getpid() && tab != std::string::npos)
            apps.push_back({pid, line.substr(tab + 1)});
    }

    std::lock_guard const lock{_mutex};
    _state.listed = started;
    _state.apps = std::move(apps);
    if (isNew)
        _state.attached = {}; // the one that was attached has ended
    if (!started)
    {
        _state.message = std::move(error);
        ++_state.messages;
    }
}

void Target::attachNow(RunningApp const &app)
{
    std::int64_t result = 0;
    bool const same = state().attached == app;
    auto const change = [&]
    {
        std::lock_guard const lock{_pipe};
        result = ask(Action::Attach,
                     static_cast<std::uint64_t>(app.pid),
                     static_cast<std::uint32_t>(app.name.size()),
                     app.name.data());
        return result == 0;
    };
    auto name = app.name;
    std::ranges::replace(name, '/', '_');
    if (same ? !change() : !Scanner::reset(change, _folder.empty() ? "" : _folder + '/' + name + ".fixed"))
    {
        fail(result == 0          ? std::string{"Wait until the scan ends."}
             : result == -ESRCH ? app.name + " is not running anymore. Refresh the list."
             : result == -EPIPE ? std::string{"The helper ended. Refresh the list."}
                                : std::format("{}: {}", app.name, std::strerror(static_cast<int>(-result))));
        return;
    }
    std::lock_guard const lock{_mutex};
    _state.attached = app;
    _state.alive = true;
}

void Target::checkNow(RunningApp const &)
{
    bool alive = false;
    {
        std::lock_guard const lock{_pipe};
        alive = ask(Action::IsAlive, 0, 0) == 0;
    }
    std::lock_guard const lock{_mutex};
    _state.alive = alive;
}

} // namespace Sonne
