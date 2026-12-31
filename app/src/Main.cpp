#include <dlfcn.h>
#include <string>
#include <vulkui/app.h>
#include <vulkui/md3.h>

#include "Logger.hpp"
#include "Process.hpp"
#include "Screen.hpp"
#include "Target.hpp"
#include "VulkUI/ScannerPanel.hpp"

using namespace Sonne;

namespace
{

constexpr uint32_t ThemeColor = 0xFFB300; // the one of the overlay
constexpr VulkUIID IdFloating = 1;        // of the window over the other apps
constexpr float BubbleDp = 72.0f;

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

void setTheme(VulkUI *ui)
{
    auto const theme = vulkui_theme_from_color(vulkui_current_frame(ui)->dark, ThemeColor, VULKUI_TONAL_SPOT);
    vulkui_set_theme(ui, &theme);
}

// Over the game: a bubble that opens into the panel.
int runFloating(VulkUIApp *app, void *)
{
    VulkUIAppConfig config{};
    config.title = "Sonne";
    auto *ui = vulkui_open(app, &config);
    if (!ui)
        return 1;

    ScannerPanel panel{process()};
    bool open = false;
    while (vulkui_next_frame(app))
    {
        auto const *frame = vulkui_current_frame(ui);
        VulkUIRect const all{0, 0, frame->width, frame->height};
        bool const wasOpen = open;

        setTheme(ui);
        if (!open)
        {
            vulkui_window_handle(app, all);
            M3Fab fab{};
            fab.margin = 8;
            open = m3_fab(ui, IdBubble, all, VULKUI_ICON_SEARCH, &fab);
        }
        else
        {
            float const header = vulkui_dp(ui, ScannerPanel::HeaderDp);
            float const icon = vulkui_dp(ui, 40);
            float const side = vulkui_dp(ui, 8);
            float const y = (header - icon) / 2 + vulkui_dp(ui, 2);
            vulkui_window_handle(app, {0, 0, all.w, header});
            panel.draw(ui);
            if (m3_icon_button(ui, IdClose, {side, y, icon, icon}, VULKUI_ICON_CLOSE, nullptr))
                vulkui_quit(app);
            if (m3_icon_button(ui, IdShrink, {all.w - side - icon, y, icon, icon}, VULKUI_ICON_REMOVE, nullptr))
                open = false;
        }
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
    VulkUIWindow window{};
    window.run = runFloating;
    window.x = 24;
    window.y = 160;
    window.width = window.height = BubbleDp;
    window.transparent = window.frameless = window.on_top = true;
    vulkui_window_open(app, IdFloating, &window);
}

} // namespace

extern "C" int vulkui_main(VulkUIApp *app)
{
    VulkUIAppConfig config{};
    config.title = "Sonne";
    auto *ui = vulkui_open(app, &config);
    if (!ui)
        return 1;

    Screen screen{target(), process()};
    if (!target().state().listed)
        target().refresh();

    while (vulkui_next_frame(app))
    {
        setTheme(ui);
        if (screen.draw(ui))
            openFloating(app);
    }
    return 0;
}
