#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace Sonne
{

struct AppInfo
{
    enum class Kind
    {
        Game,
        App,
        Background // it has no screen to open
    };

    std::string label; // empty: nothing is known
    Kind kind = Kind::Background;
};

// Where to ask about the installed apps. It is used from another thread.
class AppSource
{
public:
    static constexpr std::uint32_t IconSize = 128;

    virtual ~AppSource() = default;
    virtual AppInfo info(std::string const &package) = 0;
    // IconSize x IconSize pixels: red, green, blue and alpha. Empty if there is none.
    virtual std::vector<std::uint8_t> icon(std::string const &package) = 0;
};

// The app of a process: the other processes of an app are called package:name.
std::string packageOf(std::string_view process);

/**
 * Keeps the names and the icons of the apps, and loads them in another thread: a phone has many,
 * and each icon takes some milliseconds.
 * It has to live until the program ends, and the source too.
 */
class Apps
{
public:
    explicit Apps(AppSource &source)
        : _source{source}
    {
    }

    // Starts to load the ones that it does not have: the names of all first, and then the icons.
    void load(std::vector<std::string> const &packages);
    // There is something that is not loaded yet.
    bool loading() const;
    // Both are null until they are loaded, and stay valid after that.
    AppInfo const *info(std::string const &package) const;
    std::vector<std::uint8_t> const *icon(std::string const &package) const;

private:
    struct App
    {
        AppInfo info;
        std::vector<std::uint8_t> icon;
        bool hasInfo = false, hasIcon = false;
    };

    void work();

    AppSource &_source;
    mutable std::mutex _mutex;
    std::map<std::string, App> _apps; // none is ever removed
    bool _working = false;
};

} // namespace Sonne
