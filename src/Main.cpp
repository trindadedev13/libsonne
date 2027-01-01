#include <android/native_activity.h>
#include <atomic>
#include <dlfcn.h>
#include <string>
#include <vulkui/app.h>
#include <vulkui/adaptive.h>

#include "App/AndroidApps.hpp"
#include "Logger.hpp"
#include "Process.hpp"
#include "App/Screen.hpp"
#include "App/Target.hpp"
#include "VulkUI/VulkUIExt.hpp"
#include "VulkUI/Keypad.hpp"
#include "VulkUI/ScannerPanel.hpp"

using namespace Sonne;

namespace
{

constexpr float BubbleDp = 44.0f;
constexpr float AlivePeriod = 1.0f; // seconds

// of the windows over the other apps
enum WindowId : VulkUIID
{
    WindowPanel = 1,
    WindowKeypad
};
constexpr float PanelX = 16.0f, PanelY = 48.0f; // dp

enum Id : VulkUIID
{
    IdBubble = 0x30000000,
    IdShrink,
    IdClose
};

// The helper, that Android extracted to where this library is.
std::string helperPath()
{
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void *>(&helperPath), &info) || !info.dli_fname)
        return {};
    std::string const path = info.dli_fname;
    return path.substr(0, path.rfind('/')) + "/libsonnehelper.so";
}

// Never destroyed: the windows and the threads of the scanner share them.
// The activity is only for the first time, that is in vulkui_main().
Target &target(ANativeActivity const *activity = nullptr)
{
    // the path is from Android, and has no quotes
    static auto &one = *new Target{{"su", "-c", "exec '" + helperPath() + "'"},
                                   activity && activity->internalDataPath ? activity->internalDataPath : ""};
    return one;
}

// As target().
Apps &apps(ANativeActivity const *activity)
{
    static auto &source = *new AndroidApps{activity};
    static auto &one = *new Apps{source};
    return one;
}

Process &process()
{
    static auto &stream = *new AndroidLogStream{"sonne"};
    static auto &logger = *new ILogger{stream, "sonne", false};
    static auto &one = *new Process{logger, target()};
    return one;
}

Keypad &keypad()
{
    static auto &one = *new Keypad;
    return one;
}

// After each frame: tells the other windows what was typed in this one.
void shareKeypad(VulkUIApp *app, int &revision)
{
    if (int const now = keypad().revision(); now != revision)
    {
        revision = now;
        vulkui_wake_all(app);
    }
}

// It changes each time that a process is chosen: then the panel opens, if it was a bubble.
std::atomic<int> g_chosen{0};

// The keypad of the panel that floats.
int runKeypad(VulkUIApp *app, void *)
{
    VulkUIAppConfig config{};
    config.title = "Keypad";
    auto *ui = vulkui_open(app, &config);
    if (!ui)
    {
        keypad().close();
        return 1;
    }
    int revision = 0;
    while (vulkui_next_frame(app))
    {
        auto const *frame = vulkui_current_frame(ui);
        VulkUIExt::useLook(ui, VULKUI_FOLLOW_SYSTEM);
        vulkui_window_handle(app, {0, 0, frame->width, vulkui_dp(ui, Keypad::HeaderDp)});
        bool const isBlurred = vulkui_window_blur(app, VulkUIExt::WindowBlur, VulkUIExt::WindowRadius);
        keypad().draw(ui, {0, 0, frame->width, frame->height}, isBlurred);
        if (!keypad().isOpen())
            vulkui_quit(app);
        shareKeypad(app, revision);
    }
    return 0;
}

VulkUIWindow floating(int (*run)(VulkUIApp *, void *), float x, float y, float width, float height)
{
    VulkUIWindow window{};
    window.run = run;
    window.x = x;
    window.y = y;
    window.width = width;
    window.height = height;
    window.transparent = window.frameless = window.on_top = window.blur = true;
    return window;
}

// Over the game: the panel, that shrinks into a bubble.
int runFloating(VulkUIApp *app, void *)
{
    VulkUIAppConfig config{};
    config.title = "Sonne";
    auto *ui = vulkui_open(app, &config);
    if (!ui)
        return 1;

    ScannerPanel panel{process(), keypad()};
    bool open = true;
    int chosen = g_chosen;
    double checked = 0; // when
    int revision = 0;
    while (vulkui_next_frame(app))
    {
        auto const *frame = vulkui_current_frame(ui);
        VulkUIRect const all{0, 0, frame->width, frame->height};
        bool const wasOpen = open;

        // not around the bubble, that is round
        bool const isBlurred = vulkui_window_blur(app, open ? VulkUIExt::WindowBlur : 0, VulkUIExt::WindowRadius);
        VulkUIExt::useLook(ui, VULKUI_FOLLOW_SYSTEM);
        if (int const now = g_chosen; now != chosen)
        {
            chosen = now;
            open = true;
            vulkui_animate(ui); // it still has the size of the bubble
        }
        else if (!open)
        {
            vulkui_window_handle(app, all);
            open = VulkUIExt::button(ui, IdBubble, vulkui_inset(all, vulkui_dp(ui, 2)), {.icon = VULKUI_ICON_SEARCH, .look = VulkUIExt::Look::Filled});
        }
        else
        {
            float const header = vulkui_dp(ui, ScannerPanel::HeaderDp);
            float const icon = vulkui_dp(ui, 24);
            float const side = vulkui_dp(ui, 6);
            float const y = (header - icon) / 2;
            vulkui_window_handle(app, {0, 0, all.w, header});

            auto const state = target().state();
            if (state.alive)
            {
                if (frame->time - checked >= AlivePeriod)
                {
                    checked = frame->time;
                    target().checkAlive();
                }
                vulkui_animate_after(ui, AlivePeriod);
            }
            panel.draw(ui, state.alive ? state.attached.name.c_str() : "This process has ended", isBlurred);
            if (VulkUIExt::button(ui, IdClose, {side, y, icon, icon}, {.icon = VULKUI_ICON_CLOSE}))
            {
                panel.stopTyping();
                vulkui_quit(app);
            }
            if (VulkUIExt::button(ui, IdShrink, {all.w - side - icon, y, icon, icon}, {.icon = VULKUI_ICON_REMOVE}))
            {
                open = false;
                panel.stopTyping();
            }
            if (panel.isTyping() && !vulkui_window_is_open(app, WindowKeypad))
            {
                // Next to the panel if the screen is wide, and under it if it is tall: no window
                // leaves the screen, so one of the two is always corrected.
                auto const window = floating(runKeypad,
                                             PanelX + ScannerPanel::WidthDp + 8,
                                             PanelY + ScannerPanel::HeightDp + 8,
                                             Keypad::WidthDp,
                                             Keypad::HeightDp);
                if (!vulkui_window_open(app, WindowKeypad, &window))
                    panel.stopTyping();
            }
        }
        shareKeypad(app, revision);
        if (open != wasOpen)
            vulkui_window_resize(app,
                                 open ? ScannerPanel::WidthDp : BubbleDp,
                                 open ? ScannerPanel::HeightDp : BubbleDp);
    }
    return 0;
}

// Opens the app of the attached process, with the panel over it.
void openTarget(VulkUIApp *app, Screen &screen)
{
    auto const window = floating(runFloating, PanelX, PanelY, ScannerPanel::WidthDp, ScannerPanel::HeightDp);
    ++g_chosen;
    if (!vulkui_window_open(app, WindowPanel, &window))
    {
        screen.say("Could not open the floating window");
        return;
    }
    vulkui_wake_all(app);
    auto const name = target().state().attached.name;
    if (!launchApp(static_cast<ANativeActivity *>(vulkui_native_handle(app)), name))
        screen.say(name + " has no screen to open");
}

} // namespace

extern "C" int vulkui_main(VulkUIApp *app)
{
    VulkUIAppConfig config{};
    config.title = "Sonne";
    auto *ui = vulkui_open(app, &config);
    if (!ui)
        return 1;

    auto const *activity = static_cast<ANativeActivity *>(vulkui_native_handle(app));
    Screen screen{target(activity), apps(activity)};
    if (!target().state().listed)
        target().refresh();

    bool waiting = false; // for the user to allow the window, in the settings
    while (vulkui_next_frame(app))
    {
        VulkUIExt::useLook(ui, VULKUI_FOLLOW_SYSTEM);
        if (screen.draw(ui))
        {
            waiting = !vulkui_window_allowed(app);
            if (waiting)
            {
                screen.say("Allow Sonne to be over the other apps");
                vulkui_window_ask(app);
            }
            else
            {
                openTarget(app, screen);
            }
        }
        else if (waiting)
        {
            waiting = !vulkui_window_allowed(app);
            if (waiting)
                vulkui_animate_after(ui, 0.5f);
            else
                openTarget(app, screen);
        }
    }
    return 0;
}
