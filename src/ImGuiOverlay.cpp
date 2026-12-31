#include "Overlay.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include <imgui/imgui.h>
#include <imgui/imgui_impl_android.h>
#include <imgui/imgui_impl_opengl3.h>

#include "Logger.hpp"
#include "Process.hpp"
#include "Scanner.hpp"
#include "Strings.hpp"

namespace Sonne::Overlay
{

// printf-style formats stay macros so the compiler can still check them against their arguments.
#define STR_FMT_VALUE_FORMAT "Value format: %s"
#define STR_FMT_CANDIDATES "Candidates: %zu"
#define STR_FMT_STATUS "Status: %s%s"
#define STR_FMT_SHOWING "Showing %zu of %zu"
#define STR_FMT_SAVED_COUNT "Addresses this session: %zu"

struct HitRect
{
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    bool valid = false;
};

std::mutex g_imguiMutex;
ANativeWindow *g_androidWindow = nullptr;
bool g_androidBackendReady = false;

std::mutex g_touchMutex;
HitRect g_windowRect;
bool g_touchClaimed = false;

EGLContext g_imguiContext = EGL_NO_CONTEXT;
bool g_imguiReady = false;

bool shouldConsumeTouch(float x, float y, int action)
{
    std::lock_guard lock{g_touchMutex};
    bool consumed = g_touchClaimed;
    if (action == 0) // ACTION_DOWN
    {
        consumed = g_windowRect.valid && x >= g_windowRect.x0 && x <= g_windowRect.x1 &&
                   y >= g_windowRect.y0 && y <= g_windowRect.y1;
        g_touchClaimed = consumed;
    }
    else if (action == 2 || action == 3) // ACTION_UP or ACTION_CANCEL
    {
        consumed = g_touchClaimed;
        g_touchClaimed = false;
    }
    return consumed;
}

void drawEntry(Process &process, Scanner::Entry const &entry)
{
    std::string value;
    Scanner::describe(process, entry, value);
    ImGui::Text("0x%llX", static_cast<unsigned long long>(entry.address));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", value.c_str());
}

// Writes what is in the field of the value, as the chosen type. True if it was written.
bool drawSetButton(Process &process,
                   Scanner::Entry entry,
                   char const *text,
                   Scanner::Type const &type)
{
    entry.size = type.size;
    entry.kind = type.kind;
    return ImGui::SmallButton(Str::BtnSetValue) && Scanner::writeValue(process, entry, text);
}

void drawScanner(ILogger &logger, Process &process)
{
    static char valueText[96] = "0";
    static int typeIndex = Scanner::DefaultType;
    auto const kind = Scanner::Types[static_cast<std::size_t>(typeIndex)].kind;

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 const display = io.DisplaySize;
    auto const width = std::clamp(display.x * 0.88f, 300.0f, 620.0f);
    auto const height = std::clamp(display.y * 0.86f, 340.0f, 740.0f);
    ImGui::SetNextWindowPos(ImVec2{display.x * 0.04f, display.y * 0.05f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2{width, height}, ImGuiCond_FirstUseEver);

    ImGuiWindowFlags const flags = ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse;
    if (!ImGui::Begin(Str::WindowTitle, nullptr, flags))
    {
        ImGui::End();
        return;
    }

    auto const windowPos = ImGui::GetWindowPos();
    auto const windowSize = ImGui::GetWindowSize();
    {
        std::lock_guard lock{g_touchMutex};
        g_windowRect = {windowPos.x, windowPos.y,
                        windowPos.x + windowSize.x, windowPos.y + windowSize.y, true};
    }

    ImGui::TextUnformatted(Str::Subtitle);
    ImGui::Separator();

    auto const state = Scanner::state();
    bool const hasResults = state.resultCount > 0;

    ImGui::BeginDisabled(state.scanning);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText(Str::LabelValue, valueText, sizeof valueText, ImGuiInputTextFlags_ReadOnly);
    for (int row = 0; row < 4; ++row)
    {
        for (int col = 0; col < 4; ++col)
        {
            auto const *key = Str::KeypadKeys[row][col];
            ImGui::PushID(row * 4 + col);
            if (ImGui::Button(key, ImVec2{54.0f, 0.0f}))
                Scanner::pressKey(valueText, sizeof valueText, key, kind);
            ImGui::PopID();
            if (col != 3)
                ImGui::SameLine();
        }
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::Combo(Str::LabelType,
                 &typeIndex,
                 [](void *, int index, char const **name)
                 {
                     *name = Scanner::Types[static_cast<std::size_t>(index)].name;
                     return true;
                 },
                 nullptr,
                 static_cast<int>(Scanner::Types.size()));

    auto const type = Scanner::Types[static_cast<std::size_t>(typeIndex)];
    Scanner::Pattern pattern{};
    std::string parseError;
    bool const patternValid = Scanner::makePattern(valueText, type.kind, type.size, pattern, parseError);

    if (ImGui::Button(Str::BtnNewScan, ImVec2{-1.0f, 0.0f}))
    {
        Scanner::clearResults();
        if (patternValid)
            Scanner::startInitialScan(process, pattern, type.size, type.kind);
        else
            Scanner::setStatus(parseError);
    }

    ImGui::BeginDisabled(!hasResults || !patternValid || state.scanning);
    if (ImGui::Button(Str::BtnFilter, ImVec2{-1.0f, 0.0f}))
        Scanner::startRefineScan(process, pattern, type.size);
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!hasResults || state.scanning);
    if (ImGui::Button(Str::BtnSaveAll, ImVec2{-1.0f, 0.0f}))
        Scanner::saveAllResults();
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if (!patternValid && valueText[0] != '\0')
        ImGui::TextWrapped(STR_FMT_VALUE_FORMAT, parseError.c_str());
    ImGui::Text(STR_FMT_CANDIDATES, state.resultCount);
    ImGui::Text(STR_FMT_STATUS, state.status.c_str(), state.scanning ? Str::Processing : "");

    ImGui::Separator();
    if (ImGui::BeginTabBar(Str::IdTabs))
    {
        if (ImGui::BeginTabItem(Str::TabResults))
        {
            auto const visible = Scanner::results(0, 150);
            ImGui::Text(STR_FMT_SHOWING, visible.size(), state.resultCount);
            ImGui::BeginChild(Str::IdResultList, ImVec2{0.0f, 0.0f}, ImGuiTableFlags_Borders);
            for (auto const &entry : visible)
            {
                ImGui::PushID(static_cast<int>(entry.address & 0x7fffffff));
                drawEntry(process, entry);
                drawSetButton(process, entry, valueText, type);
                ImGui::SameLine();
                if (ImGui::SmallButton(Str::BtnSave))
                    Scanner::save(entry);
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(Str::TabSaved))
        {
            auto const saved = Scanner::saved(0, state.savedCount);
            ImGui::Text(STR_FMT_SAVED_COUNT, saved.size());
            ImGui::BeginChild(Str::IdSavedList, ImVec2{0.0f, 0.0f}, ImGuiTableFlags_Borders);
            for (std::size_t i = 0; i < saved.size(); ++i)
            {
                auto const entry = saved[i];
                ImGui::PushID(static_cast<int>(i));
                drawEntry(process, entry);
                bool frozen = entry.frozen;
                if (ImGui::Checkbox(Str::LabelFrozen, &frozen))
                    Scanner::setFrozen(process, entry, frozen);
                ImGui::SameLine();
                if (drawSetButton(process, entry, valueText, type))
                    Scanner::changeSaved(process, entry, {entry.address, type.size, type.kind});
                ImGui::SameLine();
                if (ImGui::SmallButton(Str::BtnRemove))
                    Scanner::removeSaved(entry);
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

bool initializeImGui(EGLDisplay display, EGLSurface surface)
{
    auto const context = eglGetCurrentContext();
    if (context == EGL_NO_CONTEXT || !g_androidWindow)
        return false;

    if (g_imguiReady && g_androidBackendReady && context == g_imguiContext)
        return true;

    if (g_imguiReady)
    {
        ImGui_ImplOpenGL3_Shutdown();
        if (g_androidBackendReady)
            ImGui_ImplAndroid_Shutdown();
        ImGui::DestroyContext();
        g_imguiReady = false;
        g_androidBackendReady = false;
    }

    EGLint clientVersion = 0;
    eglQueryContext(display, context, EGL_CONTEXT_CLIENT_VERSION, &clientVersion);
    if (clientVersion < 2)
        return false;

    EGLint width = 0;
    EGLint height = 0;
    if (!eglQuerySurface(display, surface, EGL_WIDTH, &width) ||
        !eglQuerySurface(display, surface, EGL_HEIGHT, &height) || width <= 0 || height <= 0)
        return false;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(1.15f);

    if (!ImGui_ImplAndroid_Init(g_androidWindow))
    {
        ImGui::DestroyContext();
        return false;
    }
    g_androidBackendReady = true;

    if (!ImGui_ImplOpenGL3_Init("#version 100"))
    {
        ImGui_ImplAndroid_Shutdown();
        g_androidBackendReady = false;
        ImGui::DestroyContext();
        return false;
    }

    g_imguiContext = context;
    g_imguiReady = true;
    return true;
}

void setWindow(ANativeWindow *window)
{
    std::lock_guard lock{g_imguiMutex};
    if (window == g_androidWindow)
        return;

    if (window)
        ANativeWindow_acquire(window);
    auto *oldWindow = g_androidWindow;

    if (g_androidBackendReady)
    {
        ImGui_ImplAndroid_Shutdown();
        g_androidBackendReady = false;
    }

    g_androidWindow = window;
    if (g_imguiReady && g_androidWindow)
        g_androidBackendReady = ImGui_ImplAndroid_Init(g_androidWindow);

    if (oldWindow)
        ANativeWindow_release(oldWindow);
}


bool processInputEvent(AInputEvent *event)
{
    std::lock_guard lock{g_imguiMutex};

    if (!g_imguiReady || !g_androidBackendReady || !ImGui::GetCurrentContext())
        return false;

    ImGui_ImplAndroid_HandleInputEvent(event);

    auto &io = ImGui::GetIO();
    auto const eventType = AInputEvent_getType(event);

    if (eventType == AINPUT_EVENT_TYPE_KEY)
        return io.WantCaptureKeyboard;

    if (eventType != AINPUT_EVENT_TYPE_MOTION)
        return false;

    auto const packedAction = AMotionEvent_getAction(event);
    auto const action = packedAction & AMOTION_EVENT_ACTION_MASK;
    auto const pointerIndex = static_cast<std::size_t>(
        (packedAction & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
        AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);

    if (pointerIndex >= AMotionEvent_getPointerCount(event))
        return false;

    switch (action)
    {
    case AMOTION_EVENT_ACTION_DOWN:
    case AMOTION_EVENT_ACTION_MOVE:
    case AMOTION_EVENT_ACTION_UP:
    case AMOTION_EVENT_ACTION_CANCEL:
        return shouldConsumeTouch(
            AMotionEvent_getX(event, pointerIndex),
            AMotionEvent_getY(event, pointerIndex),
            action == AMOTION_EVENT_ACTION_DOWN ? 0 :
            action == AMOTION_EVENT_ACTION_MOVE ? 1 :
            action == AMOTION_EVENT_ACTION_UP ? 2 : 3);

    default:
        // another finger: goes to whoever has the first one
        return shouldConsumeTouch(0.0f, 0.0f, 1);
    }
}


void render(Process &process, ILogger &logger, EGLDisplay display, EGLSurface surface)
{
    std::lock_guard lock{g_imguiMutex};
    if (!initializeImGui(display, surface))
    {
        // diagnostics: log the reason only when it changes (don't spam every frame)
        static std::string lastReason;
        auto const ctx = eglGetCurrentContext();
        EGLint cv = 0;
        EGLint w = 0;
        EGLint h = 0;
        if (ctx != EGL_NO_CONTEXT)
            eglQueryContext(display, ctx, EGL_CONTEXT_CLIENT_VERSION, &cv);
        eglQuerySurface(display, surface, EGL_WIDTH, &w);
        eglQuerySurface(display, surface, EGL_HEIGHT, &h);
        auto reason = std::format(Str::LogInitFailedFmt,
                                  static_cast<void *>(ctx),
                                  static_cast<void *>(g_androidWindow),
                                  cv, w, h);
        if (reason != lastReason)
        {
            logger.e(reason);
            lastReason = std::move(reason);
        }
        return;
    }

    static bool loggedReady = false;
    if (!loggedReady)
    {
        logger.i(Str::LogInitReady);
        loggedReady = true;
    }

    EGLint width = 0;
    EGLint height = 0;
    if (!eglQuerySurface(display, surface, EGL_WIDTH, &width) ||
        !eglQuerySurface(display, surface, EGL_HEIGHT, &height) || width <= 0 || height <= 0)
        return;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2{static_cast<float>(width), static_cast<float>(height)};
    io.DisplayFramebufferScale = ImVec2{1.0f, 1.0f};

    ImGui::NewFrame();
    drawScanner(logger, process);
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

} // namespace Sonne::Overlay
