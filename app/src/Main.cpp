#include <dlfcn.h>
#include <string>
#include <vulkui/app.h>
#include <vulkui/md3.h>

#include "Logger.hpp"
#include "Process.hpp"
#include "Screen.hpp"
#include "Target.hpp"
#include "VulkUI/Compact.hpp"
#include "VulkUI/Keypad.hpp"
#include "VulkUI/ScannerPanel.hpp"

using namespace Sonne;

namespace
{

constexpr uint32_t ThemeColor = 0xFFB300; // the one of the overlay
constexpr float BubbleDp = 44.0f;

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
Target &target()
{
    // the path is from Android, and has no quotes
    static auto &one = *new Target{{"su", "-c", "exec '" + helperPath() + "'"}};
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

void setTheme(VulkUI *ui)
{
    auto const theme = vulkui_theme_from_color(vulkui_current_frame(ui)->dark, ThemeColor, VULKUI_TONAL_SPOT);
    vulkui_set_theme(ui, &theme);
}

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
        setTheme(ui);
        vulkui_window_handle(app, {0, 0, frame->width, vulkui_dp(ui, Keypad::HeaderDp)});
        keypad().draw(ui, {0, 0, frame->width, frame->height});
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
    window.transparent = window.frameless = window.on_top = true;
    return window;
}

// Over the game: a bubble that opens into the panel.
int runFloating(VulkUIApp *app, void *)
{
    VulkUIAppConfig config{};
    config.title = "Sonne";
    auto *ui = vulkui_open(app, &config);
    if (!ui)
        return 1;

    ScannerPanel panel{process(), keypad()};
    bool open = false;
    int revision = 0;
    while (vulkui_next_frame(app))
    {
        auto const *frame = vulkui_current_frame(ui);
        VulkUIRect const all{0, 0, frame->width, frame->height};
        bool const wasOpen = open;

        setTheme(ui);
        if (!open)
        {
            vulkui_window_handle(app, all);
            open = compactButton(ui, IdBubble, vulkui_inset(all, vulkui_dp(ui, 2)), {.icon = VULKUI_ICON_SEARCH, .look = Look::Filled});
        }
        else
        {
            float const header = vulkui_dp(ui, ScannerPanel::HeaderDp);
            float const icon = vulkui_dp(ui, 24);
            float const side = vulkui_dp(ui, 6);
            float const y = (header - icon) / 2;
            vulkui_window_handle(app, {0, 0, all.w, header});
            panel.draw(ui);
            if (compactButton(ui, IdClose, {side, y, icon, icon}, {.icon = VULKUI_ICON_CLOSE}))
            {
                panel.stopTyping();
                vulkui_quit(app);
            }
            if (compactButton(ui, IdShrink, {all.w - side - icon, y, icon, icon}, {.icon = VULKUI_ICON_REMOVE}))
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

void openFloating(VulkUIApp *app)
{
    if (!vulkui_window_allowed(app))
    {
        vulkui_window_ask(app);
        return;
    }
    auto const window = floating(runFloating, PanelX, PanelY, BubbleDp, BubbleDp);
    vulkui_window_open(app, WindowPanel, &window);
}

} // namespace

extern "C" int vulkui_main(VulkUIApp *app)
{
    VulkUIAppConfig config{};
    config.title = "Sonne";
    auto *ui = vulkui_open(app, &config);
    if (!ui)
        return 1;

    Screen screen{target(), process(), keypad()};
    if (!target().state().listed)
        target().refresh();

    int revision = 0;
    while (vulkui_next_frame(app))
    {
        setTheme(ui);
        if (screen.draw(ui))
            openFloating(app);
        shareKeypad(app, revision);
    }
    return 0;
}
