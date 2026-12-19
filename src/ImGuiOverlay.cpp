#include "ImGuiOverlay.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <imgui/imgui.h>
#include <imgui/imgui_impl_android.h>
#include <imgui/imgui_impl_opengl3.h>

#include "Logger.hpp"
#include "Process.hpp"

namespace Sonne
{

namespace Str
{
    inline constexpr char const *Ready               = "Ready";
    inline constexpr char const *ScanningRegions     = "Scanning writable memory regions…";
    inline constexpr char const *InitialScanDone     = "Initial scan complete.";
    inline constexpr char const *NoCandidates        = "No candidates to filter.";
    inline constexpr char const *UseSameSize         = "Use the same size as the initial scan.";
    inline constexpr char const *CheckingCandidates  = "Checking which candidates have the new value…";
    inline constexpr char const *FilterDonePrefix    = "Filter complete: ";
    inline constexpr char const *FilterDoneSuffix    = " address(es) match the new value.";
    inline constexpr char const *SavedCountPrefix    = "Addresses saved this session: ";
    inline constexpr char const *StartingNewScan     = "Starting new scan…";
    inline constexpr char const *ErrEnterValue       = "Enter a value and choose the size: 1, 2, 4 or 8 bytes.";
    inline constexpr char const *ErrBadFloat32       = "Invalid float32 value.";
    inline constexpr char const *ErrBadFloat64       = "Invalid float64 value.";
    inline constexpr char const *ErrFloatSize        = "Floating point requires a size of 4 or 8 bytes.";
    inline constexpr char const *ErrBadSigned        = "Invalid signed integer.";
    inline constexpr char const *ErrSignedRange      = "The signed value does not fit in the chosen size.";
    inline constexpr char const *ErrBadUnsigned      = "Invalid unsigned integer.";
    inline constexpr char const *ErrUnsignedRange    = "The unsigned value does not fit in the chosen size.";
    inline constexpr char const *WindowTitle         = "Sonne - Memory Scanner";
    inline constexpr char const *Subtitle            = "Read-only scan of this process";
    inline constexpr char const *LabelValue          = "Value";
    inline constexpr char const *LabelInterpretation = "Interpretation";
    inline constexpr char const *LabelSize           = "Size";
    inline constexpr char const *KindSigned          = "Signed integer";
    inline constexpr char const *KindUnsigned        = "Unsigned integer";
    inline constexpr char const *KindFloat           = "Floating point";
    inline constexpr char const *BtnNewScan          = "New scan";
    inline constexpr char const *BtnFilter           = "Filter: keep addresses equal to the new value";
    inline constexpr char const *BtnSaveAll          = "Save all results";
    inline constexpr char const *BtnSave             = "Save";
    inline constexpr char const *BtnRemove           = "Remove";
    inline constexpr char const *TabResults          = "Results";
    inline constexpr char const *TabSaved            = "Saved";
    inline constexpr char const *Processing          = " (processing)";
    inline constexpr char const *Unreadable          = "[unreadable]";

    // Keypad keys (also compared by name in the click handler)
    inline constexpr char const *KeyDel   = "Del";
    inline constexpr char const *KeyClear = "Clear";
    inline constexpr char const *KeyHex   = "Hex";
    inline constexpr char const *Key00    = "00";

    inline constexpr std::array<char const *, 4> SizeNames{"1 byte", "2 bytes", "4 bytes", "8 bytes"};

    // ImGui widget IDs
    inline constexpr char const *IdTabs       = "scanner-tabs";
    inline constexpr char const *IdResultList = "result-list";
    inline constexpr char const *IdSavedList  = "saved-list";

    // Log messages (LogInitFailedFmt is used with std::format)
    inline constexpr char const *LogInitFailedFmt = "overlay init failed: ctx={} window={} clientVersion={} surface={}x{}";
    inline constexpr char const *LogInitReady     = "overlay initialized, rendering frames";
} // namespace Str

// printf-style formats stay macros so the compiler can still check them against their arguments.
#define STR_FMT_VALUE_FORMAT "Value format: %s"
#define STR_FMT_CANDIDATES "Candidates: %zu"
#define STR_FMT_STATUS "Status: %s%s"
#define STR_FMT_SHOWING "Showing %zu of %zu"
#define STR_FMT_SAVED_COUNT "Addresses this session: %zu"

struct SavedAddress
{
    Addr address;
    std::size_t size;
};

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

std::mutex g_dataMutex;
std::vector<Addr> g_results;
std::vector<SavedAddress> g_saved;
std::size_t g_activeSize = 0;
std::string g_status = Str::Ready;
std::atomic<bool> g_scanning{false};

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

// 0=signed integer, 1=unsigned integer, 2=floating point.
bool makePattern(char const *text,
                 int kind,
                 std::size_t size,
                 std::array<std::uint8_t, 8> &out,
                 std::string &error)
{
    if (!text || !*text || (size != 1 && size != 2 && size != 4 && size != 8))
    {
        error = Str::ErrEnterValue;
        return false;
    }

    char *end = nullptr;
    errno = 0;
    if (kind == 2)
    {
        if (size == 4)
        {
            auto const value = std::strtof(text, &end);
            if (errno || end == text || *end != '\0' || !std::isfinite(value))
            {
                error = Str::ErrBadFloat32;
                return false;
            }
            std::memcpy(out.data(), &value, sizeof value);
            return true;
        }
        if (size == 8)
        {
            auto const value = std::strtod(text, &end);
            if (errno || end == text || *end != '\0' || !std::isfinite(value))
            {
                error = Str::ErrBadFloat64;
                return false;
            }
            std::memcpy(out.data(), &value, sizeof value);
            return true;
        }
        error = Str::ErrFloatSize;
        return false;
    }

    if (kind == 0)
    {
        auto const *digits = text + (text[0] == '-' || text[0] == '+' ? 1 : 0);
        int const base = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X') ? 16 : 10;
        auto const value = std::strtoll(text, &end, base);
        if (errno || end == text || *end != '\0')
        {
            error = Str::ErrBadSigned;
            return false;
        }
        if (size < 8)
        {
            auto const bits = static_cast<int>(size * 8);
            auto const minimum = -(std::int64_t{1} << (bits - 1));
            auto const maximum = (std::int64_t{1} << (bits - 1)) - 1;
            if (value < minimum || value > maximum)
            {
                error = Str::ErrSignedRange;
                return false;
            }
        }
        std::memcpy(out.data(), &value, size);
        return true;
    }

    auto const base = text[0] == '0' && (text[1] == 'x' || text[1] == 'X') ? 16 : 10;
    auto const value = std::strtoull(text, &end, base);
    if (errno || end == text || *end != '\0' || text[0] == '-')
    {
        error = Str::ErrBadUnsigned;
        return false;
    }
    if (size < 8)
    {
        auto const maximum = (std::uint64_t{1} << (size * 8)) - 1;
        if (value > maximum)
        {
            error = Str::ErrUnsignedRange;
            return false;
        }
    }
    std::memcpy(out.data(), &value, size);
    return true;
}

void setStatus(std::string text)
{
    std::lock_guard lock{g_dataMutex};
    g_status = std::move(text);
}

void startInitialScan(Process &process, std::array<std::uint8_t, 8> pattern, std::size_t size)
{
    if (g_scanning.exchange(true))
        return;

    setStatus(Str::ScanningRegions);
    std::thread([&process, pattern, size]
                {
                    auto found = process.scanOnce(pattern.data(), size, size);
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_results = std::move(found);
                        g_activeSize = size;
                        g_status = Str::InitialScanDone;
                    }
                    g_scanning.store(false); })
        .detach();
}

void startRefineScan(Process &process, std::array<std::uint8_t, 8> pattern, std::size_t size)
{
    if (g_scanning.exchange(true))
        return;

    std::vector<Addr> snapshot;
    std::size_t activeSize = 0;
    {
        std::lock_guard lock{g_dataMutex};
        snapshot = g_results;
        activeSize = g_activeSize;
    }
    if (snapshot.empty() || size != activeSize)
    {
        g_scanning.store(false);
        setStatus(snapshot.empty() ? Str::NoCandidates : Str::UseSameSize);
        return;
    }

    setStatus(Str::CheckingCandidates);
    std::thread([&process, pattern, size, candidates = std::move(snapshot)]() mutable
                {
                    std::vector<Addr> matched;
                    matched.reserve(candidates.size());
                    std::array<std::uint8_t, 8> current{};
                    for (auto address : candidates)
                    {
                        if (process.readMemory(address, current.data(), size) !=
                            static_cast<ssize_t>(size))
                            continue;
                        if (std::memcmp(current.data(), pattern.data(), size) == 0)
                            matched.push_back(address);
                    }
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_results = std::move(matched);
                        g_status = Str::FilterDonePrefix + std::to_string(g_results.size()) +
                                   Str::FilterDoneSuffix;
                    }
                    g_scanning.store(false); })
        .detach();
}

void copyResultsToSaved()
{
    std::lock_guard lock{g_dataMutex};
    for (auto address : g_results)
    {
        auto const exists = std::any_of(g_saved.begin(), g_saved.end(),
                                        [&](SavedAddress const &entry)
                                        { return entry.address == address && entry.size == g_activeSize; });
        if (!exists)
            g_saved.push_back({address, g_activeSize});
    }
    g_status = Str::SavedCountPrefix + std::to_string(g_saved.size()) + ".";
}

void addSaved(Addr address, std::size_t size)
{
    std::lock_guard lock{g_dataMutex};
    auto const exists = std::any_of(g_saved.begin(), g_saved.end(),
                                    [&](SavedAddress const &entry)
                                    { return entry.address == address && entry.size == size; });
    if (!exists)
        g_saved.push_back({address, size});
}

void drawScanner(ILogger &logger, Process &process)
{
    static char valueText[96] = "0";
    static int kind = 0;
    static int sizeIndex = 2;
    static constexpr std::array<std::size_t, 4> sizes{1, 2, 4, 8};
    auto size = sizes[static_cast<std::size_t>(sizeIndex)];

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

    bool hasResults = false;
    std::size_t resultCount = 0;
    std::string status;
    {
        std::lock_guard lock{g_dataMutex};
        hasResults = !g_results.empty();
        resultCount = g_results.size();
        status = g_status;
    }

    ImGui::BeginDisabled(g_scanning.load());
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText(Str::LabelValue, valueText, sizeof valueText, ImGuiInputTextFlags_ReadOnly);
    static constexpr char const *keyRows[4][4] = {
        {"1", "2", "3", Str::KeyDel},
        {"4", "5", "6", "-"},
        {"7", "8", "9", "."},
        {"0", Str::Key00, Str::KeyClear, Str::KeyHex}};
    for (int row = 0; row < 4; ++row)
    {
        for (int col = 0; col < 4; ++col)
        {
            auto const *key = keyRows[row][col];
            ImGui::PushID(row * 4 + col);
            if (ImGui::Button(key, ImVec2{54.0f, 0.0f}))
            {
                auto const length = std::strlen(valueText);
                if (std::strcmp(key, Str::KeyClear) == 0)
                    valueText[0] = '\0';
                else if (std::strcmp(key, Str::KeyDel) == 0 && length > 0)
                    valueText[length - 1] = '\0';
                else if (std::strcmp(key, Str::KeyHex) == 0 && kind != 2 && length + 2 < sizeof valueText)
                {
                    valueText[0] = '0';
                    valueText[1] = 'x';
                    valueText[2] = '\0';
                }
                else if (std::strcmp(key, Str::Key00) == 0 && length + 2 < sizeof valueText)
                {
                    valueText[length] = '0';
                    valueText[length + 1] = '0';
                    valueText[length + 2] = '\0';
                }
                else if (key[0] == '-' && key[1] == '\0')
                {
                    if ((kind == 0 || kind == 2) && length + 1 < sizeof valueText &&
                        (length == 0 || valueText[0] != '-'))
                    {
                        std::memmove(valueText + 1, valueText, length + 1);
                        valueText[0] = '-';
                    }
                }
                else if (key[0] == '.' && key[1] == '\0' && kind == 2 &&
                         std::strchr(valueText, '.') == nullptr && length + 1 < sizeof valueText)
                {
                    if (length == 0)
                    {
                        valueText[0] = '0';
                        valueText[1] = '.';
                        valueText[2] = '\0';
                    }
                    else
                    {
                        valueText[length] = '.';
                        valueText[length + 1] = '\0';
                    }
                }
                else if (key[0] >= '0' && key[0] <= '9' && key[1] == '\0' &&
                         length + 1 < sizeof valueText)
                {
                    valueText[length] = key[0];
                    valueText[length + 1] = '\0';
                }
            }
            ImGui::PopID();
            if (col != 3)
                ImGui::SameLine();
        }
    }
    char const *kindLabels[] = {Str::KindSigned, Str::KindUnsigned, Str::KindFloat};
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::BeginDisabled(hasResults);
    ImGui::Combo(Str::LabelInterpretation, &kind, kindLabels, 3);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::Combo(Str::LabelSize, &sizeIndex, Str::SizeNames.data(), static_cast<int>(Str::SizeNames.size()));
    ImGui::EndDisabled();

    std::array<std::uint8_t, 8> pattern{};
    std::string parseError;
    bool const patternValid = makePattern(valueText, kind, sizes[static_cast<std::size_t>(sizeIndex)], pattern, parseError);

    if (ImGui::Button(Str::BtnNewScan, ImVec2{-1.0f, 0.0f}))
    {
        {
            std::lock_guard lock{g_dataMutex};
            g_results.clear();
            g_activeSize = 0;
            g_status = Str::StartingNewScan;
        }
        if (patternValid)
            startInitialScan(process, pattern, sizes[static_cast<std::size_t>(sizeIndex)]);
        else
            setStatus(parseError);
    }

    ImGui::BeginDisabled(!hasResults || !patternValid || g_scanning.load());
    if (ImGui::Button(Str::BtnFilter, ImVec2{-1.0f, 0.0f}))
        startRefineScan(process, pattern, sizes[static_cast<std::size_t>(sizeIndex)]);
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!hasResults || g_scanning.load());
    if (ImGui::Button(Str::BtnSaveAll, ImVec2{-1.0f, 0.0f}))
        copyResultsToSaved();
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if (!patternValid && valueText[0] != '\0')
        ImGui::TextWrapped(STR_FMT_VALUE_FORMAT, parseError.c_str());
    ImGui::Text(STR_FMT_CANDIDATES, resultCount);
    ImGui::Text(STR_FMT_STATUS, status.c_str(), g_scanning.load() ? Str::Processing : "");

    ImGui::Separator();
    if (ImGui::BeginTabBar(Str::IdTabs))
    {
        if (ImGui::BeginTabItem(Str::TabResults))
        {
            std::vector<Addr> visible;
            {
                std::lock_guard lock{g_dataMutex};
                auto const count = std::min<std::size_t>(g_results.size(), 150);
                visible.assign(g_results.begin(), g_results.begin() + count);
            }
            ImGui::Text(STR_FMT_SHOWING, visible.size(), resultCount);
            ImGui::BeginChild(Str::IdResultList, ImVec2{0.0f, 0.0f}, ImGuiTableFlags_Borders);
            for (auto address : visible)
            {
                ImGui::PushID(static_cast<int>(address & 0x7fffffff));
                ImGui::Text("0x%llX", static_cast<unsigned long long>(address));
                ImGui::SameLine();
                if (ImGui::SmallButton(Str::BtnSave))
                {
                    std::size_t activeSize = 0;
                    {
                        std::lock_guard lock{g_dataMutex};
                        activeSize = g_activeSize;
                    }
                    addSaved(address, activeSize);
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(Str::TabSaved))
        {
            std::vector<SavedAddress> saved;
            {
                std::lock_guard lock{g_dataMutex};
                saved = g_saved;
            }
            ImGui::Text(STR_FMT_SAVED_COUNT, saved.size());
            ImGui::BeginChild(Str::IdSavedList, ImVec2{0.0f, 0.0f}, ImGuiTableFlags_Borders);
            for (std::size_t i = 0; i < saved.size(); ++i)
            {
                auto const entry = saved[i];
                std::array<std::uint8_t, 8> bytes{};
                auto const read = process.readMemory(entry.address, bytes.data(), entry.size);
                ImGui::PushID(static_cast<int>(i));
                ImGui::Text("0x%llX", static_cast<unsigned long long>(entry.address));
                ImGui::SameLine();
                if (read == static_cast<ssize_t>(entry.size))
                {
                    char hex[3 * 8 + 1]{};
                    for (std::size_t j = 0; j < entry.size; ++j)
                        std::snprintf(hex + j * 3, sizeof(hex) - j * 3, "%02X ", bytes[j]);
                    ImGui::TextDisabled("[%s]", hex);
                }
                else
                    ImGui::TextDisabled("%s", Str::Unreadable);
                if (ImGui::SmallButton(Str::BtnRemove))
                {
                    std::lock_guard lock{g_dataMutex};
                    auto const target = entry;
                    auto const found = std::find_if(g_saved.begin(), g_saved.end(),
                                                    [&](SavedAddress const &candidate)
                                                    { return candidate.address == target.address && candidate.size == target.size; });
                    if (found != g_saved.end())
                        g_saved.erase(found);
                }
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

void setImGuiAndroidWindow(ANativeWindow *window)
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


int processImGuiAndroidInputEvent(AInputEvent *event)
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
        return io.WantCaptureMouse;
    }
}


void renderImGuiOverlay(Process &process, ILogger &logger, EGLDisplay display, EGLSurface surface)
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

} // namespace Sonne
