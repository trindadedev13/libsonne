#include "Apps.hpp"

#include <algorithm>
#include <thread>

namespace Sonne
{

std::string packageOf(std::string_view process)
{
    return std::string{process.substr(0, process.find(':'))};
}

void Apps::load(std::vector<std::string> const &packages)
{
    std::lock_guard lock{_mutex};
    bool isNew = false;
    for (auto const &package : packages)
        isNew |= _apps.try_emplace(package).second;
    if (!isNew || _working)
        return; // the thread also takes the new ones
    _working = true;
    std::thread{&Apps::work, this}.detach();
}

bool Apps::loading() const
{
    std::lock_guard lock{_mutex};
    return _working;
}

AppInfo const *Apps::info(std::string const &package) const
{
    std::lock_guard lock{_mutex};
    auto const found = _apps.find(package);
    return found != _apps.end() && found->second.hasInfo ? &found->second.info : nullptr;
}

std::vector<std::uint8_t> const *Apps::icon(std::string const &package) const
{
    std::lock_guard lock{_mutex};
    auto const found = _apps.find(package);
    return found != _apps.end() && found->second.hasIcon ? &found->second.icon : nullptr;
}

void Apps::work()
{
    std::unique_lock lock{_mutex};
    for (;;)
    {
        auto next = std::ranges::find_if(_apps, [](auto const &app)
                                         { return !app.second.hasInfo; });
        bool const isInfo = next != _apps.end();
        if (!isInfo)
            next = std::ranges::find_if(_apps, [](auto const &app)
                                        { return !app.second.hasIcon; });
        if (next == _apps.end())
            break;

        // what is not loaded yet is only touched here
        auto &[package, app] = *next;
        lock.unlock();
        if (isInfo)
            app.info = _source.info(package);
        else if (!app.info.label.empty())
            app.icon = _source.icon(package);
        lock.lock();
        (isInfo ? app.hasInfo : app.hasIcon) = true;
    }
    _working = false;
}

} // namespace Sonne
