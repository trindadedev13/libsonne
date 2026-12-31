/**
 * libsonnehelper.so: a program that the app runs as root, to do the only things that an app can
 * not: to see the other processes, and to read and write the memory of the chosen one. It ends
 * when the app does. See Protocol.hpp.
 */
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

#include "Protocol.hpp"

namespace
{

using namespace Sonne::Protocol;

// What is in a file of /proc, whose size is not known.
std::string readFile(int folder, char const *name)
{
    std::string text;
    int const fd = openat(folder, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return text;
    char part[1 << 14];
    for (ssize_t got; (got = read(fd, part, sizeof part)) > 0;)
        text.append(part, static_cast<std::size_t>(got));
    close(fd);
    return text;
}

std::string readName(int folder)
{
    auto const line = readFile(folder, "cmdline");
    return line.substr(0, line.find('\0'));
}

int openProcess(int pid)
{
    return open(std::format("/proc/{}", pid).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
}

// The apps have these users. Others are parts of the system, or the isolated processes of an app.
bool isApp(int folder)
{
    auto const status = readFile(folder, "status");
    auto const at = status.find("\nUid:");
    if (at == std::string::npos)
        return false;
    auto const id = std::strtoul(status.c_str() + at + 5, nullptr, 10) % 100000;
    if (id < 10000 || id >= 20000)
        return false;
    // and not a program that an app started
    char program[256]{};
    if (readlinkat(folder, "exe", program, sizeof program - 1) <= 0)
        return false;
    return std::string_view{program}.contains("/app_process");
}

unsigned long long startTime(int folder)
{
    auto const line = readFile(folder, "stat");
    // the 22nd, but the 2nd is a name that may have spaces
    auto at = line.rfind(')');
    for (int i = 2; i < 22 && at != std::string::npos; ++i)
        at = line.find(' ', at + 1);
    return at == std::string::npos ? 0 : std::strtoull(line.c_str() + at, nullptr, 10);
}

std::string list()
{
    struct Found
    {
        unsigned long long start;
        std::string line;
    };
    std::vector<Found> all;

    auto *processes = opendir("/proc");
    if (!processes)
        return {};
    while (auto const *entry = readdir(processes))
    {
        int const pid = std::atoi(entry->d_name);
        if (pid <= 0)
            continue;
        int const folder = openProcess(pid);
        if (folder < 0)
            continue;
        if (isApp(folder))
        {
            // until it has one it is "<pre-initialized>", or the one of the Zygote
            auto const name = readName(folder);
            if (name.contains('.') && !name.contains('/') && !name.contains('\n'))
                all.push_back({startTime(folder), std::format("{}\t{}\n", pid, name)});
        }
        close(folder);
    }
    closedir(processes);

    std::ranges::sort(all, std::greater{}, &Found::start);
    std::string text;
    for (auto const &found : all)
        text += found.line;
    return text;
}

// The chosen process. Its files stay open, so that they never are of another one with its pid.
class Attached
{
public:
    std::int64_t attach(int pid, std::string const &name)
    {
        int const folder = openProcess(pid);
        if (folder < 0)
            return -ESRCH;
        int const memory = openat(folder, "mem", O_RDWR | O_CLOEXEC);
        auto const error = errno;
        if (memory < 0 || readName(folder) != name)
        {
            close(folder);
            if (memory >= 0)
                close(memory);
            return memory < 0 ? -error : -ESRCH;
        }
        if (_folder >= 0)
        {
            close(_folder);
            close(_memory);
        }
        _folder = folder;
        _memory = memory;
        return 0;
    }

    std::int64_t isAlive() const
    {
        return _folder >= 0 && !readName(_folder).empty() ? 0 : -ESRCH;
    }

    std::string maps() const
    {
        return _folder >= 0 ? readFile(_folder, "maps") : std::string{};
    }

    std::int64_t readMemory(std::uint64_t address, void *data, std::size_t size) const
    {
        auto const got = pread64(_memory, data, size, static_cast<off64_t>(address));
        return got < 0 ? -errno : got;
    }

    std::int64_t writeMemory(std::uint64_t address, void const *data, std::size_t size) const
    {
        auto const put = pwrite64(_memory, data, size, static_cast<off64_t>(address));
        return put < 0 ? -errno : put;
    }

private:
    int _folder = -1, _memory = -1;
};

bool answer(std::int64_t result, void const *data = nullptr)
{
    return writeAll(STDOUT_FILENO, &result, sizeof result) &&
           (!data || result <= 0 || writeAll(STDOUT_FILENO, data, static_cast<std::size_t>(result)));
}

bool answer(std::string const &text)
{
    return answer(static_cast<std::int64_t>(text.size()), text.data());
}

} // namespace

int main()
{
    signal(SIGPIPE, SIG_IGN);
    // nothing but the answers can be there
    if (int const null = open("/dev/null", O_WRONLY); null >= 0)
        dup2(null, STDERR_FILENO);
    if (!writeAll(STDOUT_FILENO, Hello, sizeof Hello - 1))
        return 1;

    Attached process;
    std::vector<char> data;
    for (Request request; readAll(STDIN_FILENO, &request, sizeof request);)
    {
        if (request.size > MaxSize)
            return 1;
        if (data.size() < request.size)
            data.resize(request.size);
        bool const hasData = request.action == Action::Attach || request.action == Action::Write;
        if (hasData && !readAll(STDIN_FILENO, data.data(), request.size))
            return 1;

        bool ok = false;
        switch (request.action)
        {
        case Action::List:
            ok = answer(list());
            break;
        case Action::Attach:
            ok = answer(process.attach(static_cast<int>(request.address), {data.data(), request.size}));
            break;
        case Action::IsAlive:
            ok = answer(process.isAlive());
            break;
        case Action::Maps:
            ok = answer(process.maps());
            break;
        case Action::Read:
            ok = answer(process.readMemory(request.address, data.data(), request.size), data.data());
            break;
        case Action::Write:
            ok = answer(process.writeMemory(request.address, data.data(), request.size));
            break;
        }
        if (!ok)
            return 1;
    }
    return 0;
}
