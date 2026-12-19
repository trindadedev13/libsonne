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
std::string g_status = "Pronto";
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
        error = "Informe um valor e escolha o tamanho: 1, 2, 4 ou 8 bytes.";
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
                error = "Valor float32 inválido.";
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
                error = "Valor float64 inválido.";
                return false;
            }
            std::memcpy(out.data(), &value, sizeof value);
            return true;
        }
        error = "Ponto flutuante exige tamanho de 4 ou 8 bytes.";
        return false;
    }

    if (kind == 0)
    {
        auto const *digits = text + (text[0] == '-' || text[0] == '+' ? 1 : 0);
        int const base = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X') ? 16 : 10;
        auto const value = std::strtoll(text, &end, base);
        if (errno || end == text || *end != '\0')
        {
            error = "Inteiro com sinal inválido.";
            return false;
        }
        if (size < 8)
        {
            auto const bits = static_cast<int>(size * 8);
            auto const minimum = -(std::int64_t{1} << (bits - 1));
            auto const maximum = (std::int64_t{1} << (bits - 1)) - 1;
            if (value < minimum || value > maximum)
            {
                error = "O valor com sinal não cabe no tamanho escolhido.";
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
        error = "Inteiro sem sinal inválido.";
        return false;
    }
    if (size < 8)
    {
        auto const maximum = (std::uint64_t{1} << (size * 8)) - 1;
        if (value > maximum)
        {
            error = "O valor sem sinal não cabe no tamanho escolhido.";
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

    setStatus("Pesquisando regiões de memória graváveis…");
    std::thread([&process, pattern, size]
                {
                    auto found = process.scanOnce(pattern.data(), size, size);
                    {
                        std::lock_guard lock{g_dataMutex};
                        g_results = std::move(found);
                        g_activeSize = size;
                        g_status = "Pesquisa inicial concluída.";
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
        setStatus(snapshot.empty() ? "Não há candidatos para filtrar." : "Use o mesmo tamanho da pesquisa inicial.");
        return;
    }

    setStatus("Verificando quais candidatos têm o novo valor…");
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
                        g_status = "Filtro concluído: " + std::to_string(g_results.size()) +
                                   " endereço(s) correspondem ao novo valor.";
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
    g_status = "Endereços salvos nesta sessão: " + std::to_string(g_saved.size()) + ".";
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
    static constexpr std::array<char const *, 4> sizeNames{"1 byte", "2 bytes", "4 bytes", "8 bytes"};
    static constexpr std::array<std::size_t, 4> sizes{1, 2, 4, 8};
    auto size = sizes[static_cast<std::size_t>(sizeIndex)];

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 const display = io.DisplaySize;
    auto const width = std::clamp(display.x * 0.88f, 300.0f, 620.0f);
    auto const height = std::clamp(display.y * 0.86f, 340.0f, 740.0f);
    ImGui::SetNextWindowPos(ImVec2{display.x * 0.04f, display.y * 0.05f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2{width, height}, ImGuiCond_FirstUseEver);

    ImGuiWindowFlags const flags = ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse;
    if (!ImGui::Begin("Sonne - Busca de memória", nullptr, flags))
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

    ImGui::TextUnformatted("Busca somente para leitura neste processo");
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
    ImGui::InputText("Valor", valueText, sizeof valueText, ImGuiInputTextFlags_ReadOnly);
    static constexpr char const *keyRows[4][4] = {
        {"1", "2", "3", "Del"},
        {"4", "5", "6", "-"},
        {"7", "8", "9", "."},
        {"0", "00", "Clear", "Hex"}};
    for (int row = 0; row < 4; ++row)
    {
        for (int col = 0; col < 4; ++col)
        {
            auto const *key = keyRows[row][col];
            ImGui::PushID(row * 4 + col);
            if (ImGui::Button(key, ImVec2{54.0f, 0.0f}))
            {
                auto const length = std::strlen(valueText);
                if (std::strcmp(key, "Clear") == 0)
                    valueText[0] = '\0';
                else if (std::strcmp(key, "Del") == 0 && length > 0)
                    valueText[length - 1] = '\0';
                else if (std::strcmp(key, "Hex") == 0 && kind != 2 && length + 2 < sizeof valueText)
                {
                    valueText[0] = '0';
                    valueText[1] = 'x';
                    valueText[2] = '\0';
                }
                else if (std::strcmp(key, "00") == 0 && length + 2 < sizeof valueText)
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
    char const *kindLabels[] = {"Inteiro com sinal", "Inteiro sem sinal", "Ponto flutuante"};
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::BeginDisabled(hasResults);
    ImGui::Combo("Interpretação", &kind, kindLabels, 3);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::Combo("Tamanho", &sizeIndex, sizeNames.data(), static_cast<int>(sizeNames.size()));
    ImGui::EndDisabled();

    std::array<std::uint8_t, 8> pattern{};
    std::string parseError;
    bool const patternValid = makePattern(valueText, kind, sizes[static_cast<std::size_t>(sizeIndex)], pattern, parseError);

    if (ImGui::Button("Nova pesquisa", ImVec2{-1.0f, 0.0f}))
    {
        {
            std::lock_guard lock{g_dataMutex};
            g_results.clear();
            g_activeSize = 0;
            g_status = "Iniciando nova pesquisa…";
        }
        if (patternValid)
            startInitialScan(process, pattern, sizes[static_cast<std::size_t>(sizeIndex)]);
        else
            setStatus(parseError);
    }

    ImGui::BeginDisabled(!hasResults || !patternValid || g_scanning.load());
    if (ImGui::Button("Filtrar: manter endereços iguais ao novo valor", ImVec2{-1.0f, 0.0f}))
        startRefineScan(process, pattern, sizes[static_cast<std::size_t>(sizeIndex)]);
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!hasResults || g_scanning.load());
    if (ImGui::Button("Salvar todos os resultados", ImVec2{-1.0f, 0.0f}))
        copyResultsToSaved();
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if (!patternValid && valueText[0] != '\0')
        ImGui::TextWrapped("Formato do valor: %s", parseError.c_str());
    ImGui::Text("Candidatos: %zu", resultCount);
    ImGui::Text("Estado: %s%s", status.c_str(), g_scanning.load() ? " (processando)" : "");

    ImGui::Separator();
    if (ImGui::BeginTabBar("scanner-tabs"))
    {
        if (ImGui::BeginTabItem("Resultados"))
        {
            std::vector<Addr> visible;
            {
                std::lock_guard lock{g_dataMutex};
                auto const count = std::min<std::size_t>(g_results.size(), 150);
                visible.assign(g_results.begin(), g_results.begin() + count);
            }
            ImGui::Text("Exibindo %zu de %zu", visible.size(), resultCount);
            ImGui::BeginChild("result-list", ImVec2{0.0f, 0.0f}, ImGuiTableFlags_Borders);
            for (auto address : visible)
            {
                ImGui::PushID(static_cast<int>(address & 0x7fffffff));
                ImGui::Text("0x%llX", static_cast<unsigned long long>(address));
                ImGui::SameLine();
                if (ImGui::SmallButton("Salvar"))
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

        if (ImGui::BeginTabItem("Salvos"))
        {
            std::vector<SavedAddress> saved;
            {
                std::lock_guard lock{g_dataMutex};
                saved = g_saved;
            }
            ImGui::Text("Endereços nesta sessão: %zu", saved.size());
            ImGui::BeginChild("saved-list", ImVec2{0.0f, 0.0f}, ImGuiTableFlags_Borders);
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
                    ImGui::TextDisabled("[sem leitura]");
                if (ImGui::SmallButton("Remover"))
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
    return ImGui_ImplAndroid_HandleInputEvent(event);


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
        return shouldConsumeTouch(AMotionEvent_getX(event, pointerIndex),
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
        // diagnostico: loga o motivo so quando ele muda (nao spamma a cada frame)
        static std::string lastReason;
        auto const ctx = eglGetCurrentContext();
        EGLint cv = 0;
        EGLint w = 0;
        EGLint h = 0;
        if (ctx != EGL_NO_CONTEXT)
            eglQueryContext(display, ctx, EGL_CONTEXT_CLIENT_VERSION, &cv);
        eglQuerySurface(display, surface, EGL_WIDTH, &w);
        eglQuerySurface(display, surface, EGL_HEIGHT, &h);
        auto reason = std::format("overlay init failed: ctx={} window={} clientVersion={} surface={}x{}",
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
        logger.i("overlay initialized, rendering frames");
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
