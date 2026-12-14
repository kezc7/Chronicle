/*
 * Chronicle — Skyrim SE/AE chat and activity log
 * Copyright (C) 2026 kezc7
 *
 * This file is part of Chronicle.
 *
 * Chronicle is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * Chronicle is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with Chronicle. If not, see <https://www.gnu.org/licenses/>.
 */

#include "Chronicle.h"
#include "Events.h"
#include "MessageBuilder.h"
#include "DovahHubModule.h"
#include "SkyrimNet.h"
#include "DovahMenuModule.h"
#include "HistoryWriter.h"
#include "Api.h"
#include "api/Chronicle_API.h"
#include "GameThread.h"
#include "SelfTest.h"

#include <fstream>
#include <filesystem>

namespace
{
    const std::filesystem::path kSettingsPath = L"Data/SKSE/Plugins/Chronicle.json";

    // Own the callback payload before leaving the UI host's thread. Runs on
    // the game thread (the game-thread pump); see GameThread.h.
    template<class F> void MainTask(F task, std::source_location where = std::source_location::current())
    {
        GameThread::Post([task = std::move(task)]() {
            try { task(); }
            catch (const std::exception& e) { spdlog::error("Chronicle: task failed: {}", e.what()); }
            catch (...) { spdlog::error("Chronicle: task failed"); }
        }, where);
    }

    // RE::Script::CompileAndRun uses AE ID 21890, which is absent from the
    // 1.6.1130+ address library; the lookup resolves to the neighbouring
    // function (21891) and crashes. The function is ID 441582 there, as
    // ConsoleUtilSSE NG also uses.
    void CompileAndRun(RE::Script* a_script, RE::TESObjectREFR* a_target)
    {
        using func_t = void(RE::Script*, RE::ScriptCompiler*, RE::COMPILER_NAME, RE::TESObjectREFR*);
        const auto id = REL::Module::IsAE() ?
            (REL::Module::get().version() >= REL::Version(1, 6, 1130) ? 441582 : 21890) : 21416;
        REL::Relocation<func_t*> func{ REL::ID(id) };
        RE::ScriptCompiler compiler;
        func(a_script, &compiler, RE::COMPILER_NAME::kSystemWindowCompiler, a_target);
    }

    std::int64_t NowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    std::string Json(const nlohmann::json& value)
    {
        return value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }

    void AtomicWrite(const std::filesystem::path& path, std::string_view content)
    {
        std::filesystem::create_directories(path.parent_path());
        auto temp = path;
        temp += L".tmp";
        {
            std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
            stream.exceptions(std::ios::failbit | std::ios::badbit);
            stream.write(content.data(), static_cast<std::streamsize>(content.size()));
            stream.flush();
        }
        if (std::filesystem::exists(path)) {
            auto backup = path;
            backup += L".bak";
            std::filesystem::copy_file(path, backup, std::filesystem::copy_options::overwrite_existing);
        }
        if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error("Cannot replace file (Windows error " + std::to_string(GetLastError()) + ")");
        }
    }
}

void Chronicle::OnDataLoaded()
{
    spdlog::info("Chronicle " CHRONICLE_VERSION ": OnDataLoaded");
    GameThread::LogThreads("kDataLoaded");
    // "Auto" language follows Skyrim's sLanguage (e.g. ENGLISH, FRENCH, GERMAN).
    if (auto* ini = RE::INISettingCollection::GetSingleton()) {
        if (auto* setting = ini->GetSetting("sLanguage:General");
            setting && setting->GetType() == RE::Setting::Type::kString && setting->GetString()) {
            m_gameLanguage = setting->GetString();
        }
    }
    m_language = static_cast<int>(ChronicleRuntime::ResolveLanguage("auto", m_gameLanguage));
    spdlog::info("Chronicle: game language '{}'", m_gameLanguage);
    {
        std::lock_guard lock(m_padMutex);
        m_padGate.Set(ChronicleRuntime::ParsePadCombo("lb+y"));  // until the settings file says otherwise
    }
    DovahMenuModule::SetDescription(Text(ChronicleRuntime::Phrase::MenuDescription));
    RegisterEventSinks();
    InitUiHost();
}

void Chronicle::OnPreLoadGame()
{
    GameThread::Check();
    ++m_worldRevision;
    m_gameLoaded = false;
    m_state.loaded = false;
    UiHost().SetGameLoaded(false);
    m_launcherOpenUntil = {};
    DovahMenuModule::SetEnabled(false);
    ForceCloseInput();
    SubtitlePoller::GetSingleton().Stop();
    TopicInfoEventSink::GetSingleton().Clear();
    ChronicleSkyrimNet::Clear();
    {
        std::lock_guard lock(m_uiMutex);
        m_pendingUI.clear();
    }
    {
        std::lock_guard lock(m_dedupMutex);
        m_lastMessage.reset();
        m_echoFilter.Clear();
    }
    m_lastSubtitle.clear();
    m_messageCount = 0;
    {
        std::lock_guard lock(m_padMutex);
        m_padGate.Reset();
    }
    DropHistory();
    UpdateVisibility();
}

void Chronicle::OnPostLoadGame()
{
    OnWorldReady();
}

void Chronicle::OnWorldReady()
{
    GameThread::Check();
    if (m_gameLoaded.exchange(true)) {
        UpdateVisibility();
        return;
    }
    m_state.loaded = true;
    UiHost().SetGameLoaded(true);
    DovahMenuModule::SetEnabled(true);
    if (!profileId.load()) {
        profileId = static_cast<std::uint64_t>(std::chrono::system_clock::now().time_since_epoch().count());
    }
    spdlog::info("Chronicle: world ready; profile {}", profileId.load());
    LoadHistory();
    PublishRuntime();
    UpdateVisibility();
    SubtitlePoller::GetSingleton().Start();
    FlushPendingUI();
}

void Chronicle::RegisterEventSinks()
{
    if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
        auto* sink = &ChronicleInputSink::GetSingleton();
        input->AddEventSink(sink);
        // Run first: AddEventSink appends, so kStop while typing would only hide
        // keys from mods registered after Chronicle, not their hotkeys before it.
        RE::BSSpinLockGuard locker(input->lock);
        auto& sinks = input->sinks;
        if (const auto it = std::find(sinks.begin(), sinks.end(), sink); !input->notifying && it != sinks.end()) {
            std::rotate(sinks.begin(), it, it + 1);
        }
    }
    if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink(&MenuEventSink::GetSingleton());
    if (auto* events = SKSE::GetModCallbackEventSource()) events->AddEventSink(&SkyrimNetEventSink::GetSingleton());
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
        events->AddEventSink<RE::TESHitEvent>(&CombatEventSink::GetSingleton());
        events->AddEventSink<RE::TESDeathEvent>(&DeathEventSink::GetSingleton());
        events->AddEventSink<RE::TESTopicInfoEvent>(&TopicInfoEventSink::GetSingleton());
    }
    if (auto* levels = RE::LevelIncrease::GetEventSource()) levels->AddEventSink(&LevelUpEventSink::GetSingleton());
    ChronicleSkyrimNet::RegisterSinks();
}

void Chronicle::InitUiHost()
{
    UiHost().SetPageReloadHandler([](std::uint64_t page) {
        MainTask([page] { Chronicle::GetSingleton()->ReplayPage(page); });
    });
    const bool created = UiHost().CreateView([] {
        MainTask([] { Chronicle::GetSingleton()->OnViewReady(); });
    });
    spdlog::info("Chronicle: {} host {}", UiHost().Name(), created ? "view created" : "unavailable");
}

void Chronicle::OnViewReady()
{
    auto& host = UiHost();
    if (!host.ViewValid()) return;
    // A line or command typed before a load is not run in the next world (CHRON-51).
    host.RegisterListener("playerInput", [](const char* text) {
        if (!text) return;
        MainTask([payload = std::string(text), world = GetSingleton()->WorldRevision()] {
            if (GetSingleton()->WorldRevision() != world) {
                spdlog::info("Chronicle: chat submit dropped: a game was loaded since it was typed");
                return;
            }
            GetSingleton()->OnPlayerInput(payload);
        });
    });
    host.RegisterListener("consoleCommand", [](const char* text) {
        if (!text) return;
        MainTask([payload = std::string(text), world = GetSingleton()->WorldRevision()] {
            if (GetSingleton()->WorldRevision() != world) {
                spdlog::info("Chronicle: console command dropped: a game was loaded since it was typed");
                return;
            }
            GetSingleton()->OnConsoleCommand(payload);
        });
    });
    host.RegisterListener("settingsChanged", [](const char* text) {
        if (text) MainTask([payload = std::string(text)] { GetSingleton()->OnSettingsChanged(payload); });
    });
    host.RegisterListener("exportHistory", [](const char* text) {
        if (text) MainTask([payload = std::string(text)] { GetSingleton()->ExportHistory(payload); });
    });
    host.RegisterListener("historyImport", [](const char* text) {
        if (text) MainTask([payload = std::string(text)] { GetSingleton()->OnHistoryImport(payload); });
    });
    host.RegisterListener("historyCleared", [](const char* text) {
        if (text) MainTask([payload = std::string(text)] { GetSingleton()->OnHistoryCleared(payload); });
    });
    // Listeners run on the host's thread; focus changes touch game state, so they go to the pump too.
    host.RegisterListener("focusAcquired", [](const char*) { MainTask([] { GetSingleton()->RequestFocus(); }); });
    host.RegisterListener("focusReleased", [](const char*) { MainTask([] { GetSingleton()->RequestUnfocus(); }); });
    host.RegisterListener("uiReady", [](const char*) { MainTask([] { GetSingleton()->Bootstrap(); }); });
    host.RegisterListener("escapeLayer", [](const char* text) {
        const bool open = text && std::string_view(text) == "1";
        MainTask([open] { GetSingleton()->SetEscapeLayer(open); });
    });
    // CHRON-45 and CHRON-46: the chat bar asks; the answers go back as scripts.
    host.RegisterListener("commandsQuery", [](const char*) {
        MainTask([] { GetSingleton()->InvokeUI("setCommands(" + ChronicleApi::CommandsJson() + ")"); });
    });
    host.RegisterListener("addresseeQuery", [](const char*) {
        MainTask([] { GetSingleton()->InvokeUI("setAddressee(" + ChronicleSkyrimNet::PreviewJson() + ")"); });
    });
    host.RegisterListener("pointerSeen", [](const char* text) {
        const bool press = text && std::string_view(text) == "press";
        MainTask([press] { GetSingleton()->OnPointerSeen(press); });
    });
    host.RegisterListener("padStyle", [](const char* text) {
        const bool navigation = text && std::string_view(text) == "navigation";
        MainTask([navigation] { GetSingleton()->SetPadStyle(navigation); });
    });
    host.RegisterListener("diagnostics", [](const char*) { MainTask([] { GetSingleton()->Diagnostics(); }); });
    host.RegisterListener("selfTestReply", [](const char* text) {
        if (text) MainTask([payload = std::string(text)] { ChronicleSelfTestRun::OnPageReply(payload); });
    });
    m_viewReady = true;
    spdlog::info("Chronicle: listeners ready, waiting for UI handshake");
}

void Chronicle::Bootstrap()
{
    if (!m_viewReady || m_bootstrapped) return;
    std::string warning;
    const auto settings = ReadSettingsFile(true, warning);
    m_bootstrapped = true;
    m_state.ready = true;
    InvokeUI(BootstrapScript(settings, warning));
    PublishRuntime();
    UpdateVisibility();
    FlushPendingUI();
}

// CHRON-30: a page the host loaded again (Magelight releases hidden views when
// the game runs short of video memory) has lost the handshake, so that page
// alone is sent it again: the settings file, the character and the save's
// stretches of play (its history comes back from them), and the visibility.
// The other copy keeps what it shows, including a settings preview.
void Chronicle::ReplayPage(std::uint64_t page)
{
    GameThread::Check();
    auto& host = UiHost();
    if (!m_bootstrapped || !m_viewReady || !host.ViewValid()) {
        spdlog::info("Chronicle: {} page loaded again before the first handshake; it asks for one itself", host.Name());
        return;
    }
    std::string warning;
    const auto settings = ReadSettingsFile(false, warning);
    host.InvokePage(page, BootstrapScript(settings, warning).c_str());
    host.InvokePage(page, RuntimeScript().c_str());
    host.InvokePage(page, m_hidden ? "setVisibility(false)" : "setVisibility(true)");
    spdlog::info("Chronicle: {} page {} handed its settings, character and visibility again{}", host.Name(), page,
        m_gameLoaded ? "" : " (no game loaded)");
}

// The settings file as the page gets it. The first read of a session also
// moves an old Language value to the suite's code and applies the settings
// natively; a page loaded again only needs to see what native already uses.
nlohmann::json Chronicle::ReadSettingsFile(bool firstRead, std::string& warning)
{
    nlohmann::json settings = nullptr;
    try {
        if (std::filesystem::exists(kSettingsPath)) {
            if (std::filesystem::file_size(kSettingsPath) > 65536) throw std::runtime_error("Settings file exceeds 64 KB");
            std::ifstream input(kSettingsPath);
            input >> settings;
            input.close();
            // An older Language value ("zh", "zh-Hans", an English name) is
            // written back once as the suite's code.
            if (firstRead && settings.contains("general") && settings["general"].is_object() &&
                settings["general"].contains("language") && settings["general"]["language"].is_string()) {
                const auto stored = settings["general"]["language"].get<std::string>();
                const auto code = ChronicleRuntime::CanonicalLanguage(stored);
                if (!code.empty() && code != stored) {
                    settings["general"]["language"] = code;
                    try {
                        AtomicWrite(kSettingsPath, settings.dump(2));
                        spdlog::info("Chronicle: language '{}' is stored as {} from now on", stored, code);
                    } catch (const std::exception& e) {
                        // The settings still load; the next Apply writes the code.
                        spdlog::warn("Chronicle: language '{}' read as {}, but the file was not rewritten: {}", stored, code, e.what());
                    }
                }
            }
            if (firstRead) ApplyNativeSettings(settings);
        }
    } catch (const std::exception& e) {
        settings = nullptr;
        warning = e.what();
        spdlog::warn("Chronicle: Settings file could not be loaded: {}", warning);
    }
    return settings;
}

std::string Chronicle::BootstrapScript(const nlohmann::json& settings, const std::string& warning) const
{
    // Hosts whose pages cannot fetch config.json hand the first-run defaults over here.
    nlohmann::json defaults = nullptr;
    if (const auto text = UiHost().FirstRunDefaults(); !text.empty()) {
        try { defaults = nlohmann::json::parse(text); }
        catch (const std::exception& e) { spdlog::warn("Chronicle: bundled config.json unreadable: {}", e.what()); }
    }
    return "nativeBootstrap(" + Json({{"settings", settings}, {"defaults", defaults}, {"warning", warning},
        {"version", CHRONICLE_VERSION}, {"nativeHotkeys", true}, {"gameLanguage", m_gameLanguage},
        {"host", UiHost().Name()}}) + ")";
}

void Chronicle::UpdateVisibility()
{
    GameThread::Check();
    // Seed from live menu state: startup open events may predate our listener.
    if (auto* ui = RE::UI::GetSingleton()) {
        static constexpr std::string_view names[] = {
            "Main Menu", "Loading Menu", "LoadWaitSpinner", "Fader Menu", "SystemMenu", "TweenMenu",
            "InventoryMenu", "MagicMenu", "MapMenu", "ContainerMenu", "Journal Menu", "LevelUpMenu",
            "StatsMenu", "SleepWaitMenu", "FavoritesMenu", "BarterMenu",
            "CraftingMenu", "Crafting Menu", "SmithingMenu", "Smithing Menu",
            "AlchemyMenu", "Alchemy Menu", "EnchantingMenu", "Enchanting Menu",
            "CookingMenu", "Cooking Menu", "PhotoMenu", "PrismaUI_FocusMenu", "MeridianUI_FocusMenu", "MagelightFocus", "Console",
            "RaceSex Menu", "Book Menu", "Lockpicking Menu", "Training Menu", "GiftMenu",
            "Tutorial Menu", "Credits Menu", "Mod Manager Menu", "CustomMenu", "Dialogue Menu"
        };
        for (auto name : names) {
            const bool open = ui->IsMenuOpen(name);
            auto flags = ChronicleRuntime::kInputMenuFlags;
            if (open) {
                if (const auto menu = ui->GetMenu(name)) flags = menu->menuFlags.underlying();
            }
            m_state.Menu(name, open, flags);
        }
    }
    m_state.ownFocusMenu = UiHost().FocusMenu();
    m_state.ownsFocus = m_hadFocus || UiHost().HasFocus();
    const bool visible = m_state.Visible();
    if (!visible && !m_hidden) ForceCloseInput();
    if (UiHost().ViewValid() && m_viewReady) {
        InvokeUI(visible ? "setVisibility(true)" : "setVisibility(false)");
        UiHost().Show(visible);
    }
    if (m_hidden.exchange(!visible) == visible) ChronicleApi::Dispatch(CHRONICLE_API::kMsgVisibility, { { "visible", visible } });
    if (m_launcherOpenUntil != std::chrono::steady_clock::time_point{}) {
        if (std::chrono::steady_clock::now() > m_launcherOpenUntil) {
            m_launcherOpenUntil = {};
            spdlog::info("Chronicle: DovahMenu open dropped: Chronicle stayed hidden");
        } else if (visible && UiHost().ViewValid() && m_viewReady && !UiHost().AnyFocus()) {
            m_launcherOpenUntil = {};
            HoldKeyboard();
            InvokeUI("nativeHotkey(\"settings\")");
        }
    }
    PublishInputGate();
}

void Chronicle::PublishInputGate()
{
    GameThread::Check();
    bool console = false;
    if (auto* ui = RE::UI::GetSingleton()) console = ui->IsMenuOpen("Console");
    // A menu whose close event went astray mustn't hold the keys for good.
    if (auto* ui = RE::UI::GetSingleton()) {
        std::erase_if(m_state.keyboardMenus, [ui](const std::string& name) {
            return name != ChronicleRuntime::kMenuFrameworkMenu && name != ChronicleRuntime::kDovahHubMenu && !ui->IsMenuOpen(name);
        });
    }
    m_gateKeysFree = m_state.KeysFree() && !console;
    m_gateDialogueOnly = m_state.DialogueOnly() && !console;
    m_gateUserHidden = m_state.userHidden;
}

void Chronicle::OpenFromLauncher()
{
    if (!m_bootstrapped || !m_gameLoaded || !UiHost().Available()) {
        spdlog::info("Chronicle: DovahMenu open ignored: no game loaded");
        return;
    }
    spdlog::info("Chronicle: opened from DovahMenu (settings)");
    if (m_state.userHidden) ToggleUserHidden();
    // DovahMenu's own focus menu may still be closing: the settings window
    // opens once Chronicle is visible and nothing holds focus, within two
    // seconds. The chat bar stays on Chronicle's own input key.
    m_launcherOpenUntil = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    UpdateVisibility();
}

void Chronicle::SetApiHidden(bool hidden)
{
    if (m_state.apiHidden == hidden) return;
    m_state.apiHidden = hidden;
    spdlog::info("Chronicle: {} by another mod", hidden ? "hidden" : "shown");
    UpdateVisibility();
}

void Chronicle::PublishRuntime()
{
    if (!m_bootstrapped) return;
    InvokeUI(RuntimeScript());
}

std::string Chronicle::RuntimeScript() const
{
    std::string name;
    if (m_gameLoaded) {
        if (auto* player = RE::PlayerCharacter::GetSingleton()) name = player->GetName();
    }
    return "setRuntime(" + Json({
        {"loaded", m_gameLoaded.load()}, {"profile", m_gameLoaded ? std::to_string(profileId.load()) : ""},
        {"character", ChronicleUtf8::ReplaceInvalid(name).value},
        // The page offers its old localStorage lines once when this is true.
        {"historyEmpty", m_historyProfile != 0 && m_history.Empty()},
        // CHRON-41: the window's lines are native's, the loaded save's own; none without a character.
        {"lines", m_gameLoaded && m_historyProfile ? ChronicleHistory::WindowLines(m_history, m_lineage) : nlohmann::json::array()},
        // The loaded save's stretches of play; null shows every line (CHRON-18).
        {"lineage", m_gameLoaded && !m_lineage.ShowsAll() ? m_lineage.ToJson() : nlohmann::json(nullptr)}
    }) + ")";
}

void Chronicle::OnLineageLoaded(std::optional<std::vector<ChronicleHistory::Lineage::Range>> ranges)
{
    GameThread::Check();
    if (!ranges) {
        m_lineage = ChronicleHistory::Lineage::All();
        return;
    }
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    m_lineage = ChronicleHistory::Lineage::Loaded(std::move(*ranges), now);
}

std::vector<ChronicleHistory::Lineage::Range> Chronicle::LineageForSave() const
{
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    // Stretches older than the oldest line kept can go: no line is there to show.
    const bool complete = m_historyProfile && m_persistHistory && !m_history.Empty();
    return m_lineage.ForSave(now, complete ? m_history.Lines().front().timestamp : 0);
}

std::size_t Chronicle::FoldedLines() const
{
    return static_cast<std::size_t>(std::count_if(m_history.Lines().begin(), m_history.Lines().end(),
        [this](const auto& line) { return !m_lineage.Contains(line.timestamp); }));
}

void Chronicle::Tick()
{
    if (!m_gameLoaded) return;
    PollMenuFramework();
    // Catches a DovahHub close whose message was missed.
    OnDovahHubOpen(DovahHubModule::IsOpen());
    // Menus can unfocus a view without delivering an Escape key to JavaScript.
    if (!UiHost().ViewValid()) return;
    const bool focused = UiHost().HasFocus();
    if (m_hadFocus) {
        m_focusSeen = m_focusSeen || focused;
        if (focused) m_captureArrived = true;
        const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - m_focusGrantedAt).count();
        if (ChronicleRuntime::FocusLost(focused, m_focusSeen, static_cast<int>(std::min<long long>(waited, 60000)))) {
            spdlog::info("Chronicle: focus {}", m_focusSeen ? "lost" : "never arrived");
            EndPointerWatch();
            m_hadFocus = false;
            m_focusSeen = false;
            m_keyboardCapture = false;
            ++m_focusRevision;
            InvokeUI("closeInteraction(false)");
            InvokeUI("focusResult(false, 'focus.closed')");
        }
    }
    // Host menus can stay open across focus handoffs, or close without an
    // event reaching us. Reconcile both hosts even while Chronicle is hidden.
    if (auto* ui = RE::UI::GetSingleton()) {
        for (const auto name : { "PrismaUI_FocusMenu", "MagelightFocus" }) {
            m_state.Menu(name, ui->IsMenuOpen(name));
        }
    }
    m_state.ownFocusMenu = UiHost().FocusMenu();
    m_state.ownsFocus = m_hadFocus || focused;
    if (m_state.Visible() == m_hidden.load()) UpdateVisibility();
    PublishInputGate();
}

void Chronicle::PollMenuFramework()
{
    // SKSE Menu Framework 3 exports this; older versions and absent installs are skipped.
    using IsOpenFn = bool (*)();
    static const auto isOpen = [] {
        const auto module = GetModuleHandleW(L"SKSEMenuFramework.dll");
        return module ? reinterpret_cast<IsOpenFn>(GetProcAddress(module, "IsAnyBlockingWindowOpened")) : nullptr;
    }();
    if (!isOpen) return;
    const bool open = isOpen();
    if (open == m_menuFrameworkOpen) return;
    m_menuFrameworkOpen = open;
    OnMenuOpenClose(ChronicleRuntime::kMenuFrameworkMenu, open);
}

void Chronicle::OnDovahHubOpen(bool open)
{
    if (open == m_dovahHubOpen) return;
    m_dovahHubOpen = open;
    OnMenuOpenClose(ChronicleRuntime::kDovahHubMenu, open);
}

void Chronicle::OnMenuOpenClose(std::string_view name, bool opening)
{
    GameThread::Check();  // MenuEventSink posts here from whatever thread the event came on
    if (opening && name == "Main Menu") {
        OnPreLoadGame();
        // Only SKSE's Revert clears the character id. A session started from
        // the Main Menu without a load or New Game gets its own id.
        profileId = 0;
        m_lineage = ChronicleHistory::Lineage::All();
        m_state.Menu(name, true);
        PublishRuntime();
    }
    std::uint32_t flags = ChronicleRuntime::kInputMenuFlags;
    if (opening) {
        if (auto* ui = RE::UI::GetSingleton()) {
            if (const auto menu = ui->GetMenu(name)) flags = menu->menuFlags.underlying();
        }
        if (ChronicleRuntime::InterruptsFocus(name, flags)) {
            if (m_keyboardCapture || m_hadFocus) spdlog::info("Chronicle: '{}' opened, closing Chronicle input", name);
            ForceCloseInput();
        }
    }
    m_state.Menu(name, opening, flags);
    PublishInputGate();
    // One deferred reconciliation lets Skyrim finish updating its menu stack.
    MainTask([this, menu = std::string(name), opening] {
        if (!opening && (menu == "Loading Menu" || menu == "Fader Menu") && !m_gameLoaded) {
            auto* ui = RE::UI::GetSingleton();
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (ui && player && player->Is3DLoaded() && !ui->IsMenuOpen("Main Menu") &&
                !ui->IsMenuOpen("Loading Menu") && !ui->IsMenuOpen("Fader Menu")) OnWorldReady();
        }
        UpdateVisibility();
    });
}

void Chronicle::ForceCloseInput()
{
    ++m_focusRevision; // invalidate any focus request queued before this menu/load
    EndPointerWatch();
    m_hadFocus = false;
    m_focusSeen = false;
    m_keyboardCapture = false;
    SetEscapeLayer(false);  // the page's list closes with the interaction
    {
        // A host may keep a combo button's release from the game while
        // Chronicle has the pad: nothing counts as held after an interaction (CHRON-36).
        std::lock_guard lock(m_padMutex);
        m_padGate.Reset();
    }
    if (!UiHost().ViewValid() || !m_viewReady) return;
    UiHost().Unfocus();
    InvokeUI("closeInteraction(false)");
}

// Game thread. While the page has a small layer open over the chat window (a
// list, the chat bar's channel menu or its "/" commands), Escape (and B on
// Magelight) closes that layer there instead of the whole interaction
// (CHRON-32, CHRON-57).
void Chronicle::SetEscapeLayer(bool open)
{
    if (m_escapeLayer.exchange(open) == open) return;
    UiHost().CaptureEscape(open);
}

// CHRON-56: on Magelight no click reached the window while keys did. The page
// reports the first mouse event of each open window, and the log says whether
// one came, for the first few windows of a session.
namespace
{
    constexpr int kPointerLogs = 10;
}

void Chronicle::OnPointerSeen(bool press)
{
    GameThread::Check();
    if (m_pointerSeen) return;
    m_pointerSeen = true;  // the page reports only while its window is open
    if (m_pointerLogs >= kPointerLogs) return;
    ++m_pointerLogs;
    spdlog::info("Chronicle: the mouse reaches Chronicle's window on {} (a {})", UiHost().Name(), press ? "click" : "move");
}

void Chronicle::EndPointerWatch()
{
    const bool watched = m_hadFocus && m_focusSeen;
    const bool seen = m_pointerSeen;
    m_pointerSeen = false;
    if (!watched || seen || m_pointerLogs >= kPointerLogs) return;
    ++m_pointerLogs;
    spdlog::info("Chronicle: no mouse event reached Chronicle's window on {} while it was open", UiHost().Name());
}

void Chronicle::SetPadStyle(bool navigation)
{
    UiHost().SetPadStyle(navigation);
}

void Chronicle::RequestFocus()
{
    const auto revision = ++m_focusRevision;
    MainTask([this, revision] {
        if (revision != m_focusRevision) return;
        if (!m_bootstrapped || m_hidden || !m_gameLoaded) {
            m_keyboardCapture = false;
            InvokeUI("focusResult(false, 'focus.unavailable')");
            return;
        }
        auto& host = UiHost();
        if (host.AnyFocus() && !host.HasFocus()) {
            m_keyboardCapture = false;
            InvokeUI("focusResult(false, 'focus.otherMod')");
            return;
        }
        const bool fresh = !m_hadFocus;  // a new window, not a second request for this one
        const bool focused = host.Focus();
        m_hadFocus = focused;
        m_focusSeen = focused && host.HasFocus();
        m_captureArrived = m_focusSeen;
        if (fresh || !focused) m_pointerSeen = false;
        m_focusGrantedAt = std::chrono::steady_clock::now();
        m_keyboardCapture = focused;
        spdlog::info("Chronicle: focus request -> {}", focused ? "success" : "FAILED");
        InvokeUI(focused ? "focusResult(true, 'focus.active')" :
                          "focusResult(false, 'focus.failed')");
    });
}

void Chronicle::RequestUnfocus()
{
    const auto revision = ++m_focusRevision;
    MainTask([this, revision] {
        if (revision != m_focusRevision) return;
        ForceCloseInput();
    });
}

void Chronicle::SendMessage(std::string_view channel, std::string_view speaker, std::string_view message,
    ChronicleHistory::Attribution attribution, std::uint64_t world)
{
    // Always copy/sanitize before the borrowed strings leave the producer.
    // Every game event and UI delivery is then serialized on the main thread.
    try {
        // The world the line was captured in, not the one this runs in (CHRON-51).
        if (!ChronicleRuntime::SameWorld(world, m_worldRevision.load(), m_gameLoaded.load())) return;
        const auto revision = world == ChronicleRuntime::kCurrentWorld ? m_worldRevision.load() : world;
        // SkyrimNet text, not the player's own dialogue choices ("[Persuade] ..."):
        // voice directions are dropped and a narrated action inside a reply
        // becomes its own narrator line, in order.
        std::string cleaned;
        const bool playerChoice = channel == "dialogue" && attribution.speakerFormId == 0x14;
        if ((channel == "skyrimnet" || channel == "dialogue" || channel == "narrator") && !playerChoice) {
            cleaned = ChronicleRuntime::StripAudioTags(message);
            if (cleaned.empty()) return;
            if (channel != "narrator") {
                const auto segments = ChronicleRuntime::SplitNarration(cleaned);
                if (segments.size() > 1) {
                    for (const auto& segment : segments) {
                        if (segment.narration) {
                            SendMessage("narrator", Text(ChronicleRuntime::Phrase::Narrator), segment.text,
                                ChronicleHistory::Attribution{ {}, {}, {}, {}, attribution.source, attribution.distance }, revision);
                        } else {
                            SendMessage(channel, speaker, segment.text, attribution, revision);
                        }
                    }
                    return;
                }
            }
            message = cleaned;
        }
        // One line holds at most 4 KB of text, cut on a whole character, so a
        // mod's long event can't push the history file past its size (CHRON-50).
        message = ChronicleUtf8::Cut(message, ChronicleHistory::kMaxLineBytes);
        // Narration SkyrimNet voices reaches Chronicle as dialogue, often under
        // the player's name; it belongs to the narrator.
        const auto narrator = Text(ChronicleRuntime::Phrase::Narrator);
        if ((channel == "skyrimnet" || channel == "dialogue") && ChronicleRuntime::IsNarration(message)) {
            channel = "narrator";
            speaker = narrator;
            attribution = ChronicleHistory::Attribution{ {}, {}, {}, {}, attribution.source, attribution.distance };
        }
        auto payload = MessageBuilder::Build(channel, speaker, message);
        MainTask([this, revision, payload = std::move(payload), attribution = std::move(attribution)] {
            if (!m_gameLoaded || revision != m_worldRevision) return;
            const auto data = nlohmann::json::parse(payload);
            const auto channel = data.at("channel").get<std::string>();
            const auto speaker = data.at("speaker").is_null() ? std::string{} : data.at("speaker").get<std::string>();
            const auto message = data.at("message").get<std::string>();
            if (message.empty() || IsDuplicate(channel, speaker, message)) return;
            const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            if (m_echoFilter.IsEcho(channel, speaker, message, nowMs)) {
                spdlog::info("Chronicle: {} line from '{}' repeats a SkyrimNet line; not shown", channel, speaker);
                return;
            }
            ++m_messageCount;
            ChronicleHistory::Line line{ channel, speaker, message, data.value("timestamp", std::int64_t{ 0 }) };
            line.source = attribution.source;
            line.speakerFormId = attribution.speakerFormId;
            line.speakerBase = attribution.speakerBase;
            line.ownerQuest = attribution.ownerQuest;
            line.topicKind = attribution.topicKind;
            if (auto* calendar = RE::Calendar::GetSingleton()) {
                line.gameDays = calendar->GetDaysPassed();
                line.gameHour = calendar->GetHour();
            }
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                const char* place = nullptr;
                if (auto* location = player->GetCurrentLocation()) place = location->GetFullName();
                if ((!place || !*place) && player->GetParentCell()) place = player->GetParentCell()->GetFullName();
                if (place) line.place = ChronicleUtf8::ReplaceInvalid(place).value;
            }
            RecordHistory(line);
            if (channel == "dialogue") {
                m_lastSubtitle = message;
                if (line.speakerFormId && line.speakerFormId != 0x14) {
                    m_lastSpeakerFormId = line.speakerFormId;
                    m_lastOwnerQuest = line.ownerQuest;
                }
            }
            ChronicleApi::Deliver(line, attribution.distance);
            // With its history id (0 when not kept): a page handed it in the handshake skips it (CHRON-41).
            // With its history id (CHRON-41) and its place and game time, for the
            // journal dividers (CHRON-48), when it has them.
            std::string script = "addMessage(" + payload + ")";
            if (line.id || !line.place.empty() || line.gameDays > 0.0) {
                auto withId = data;
                if (line.id) withId["id"] = line.id;
                if (!line.place.empty()) withId["place"] = line.place;
                if (line.gameDays > 0.0) {
                    withId["gameDays"] = line.gameDays;
                    withId["gameHour"] = line.gameHour;
                }
                script = "addMessage(" + Json(withId) + ")";
            }
            // A hidden view still receives messages, so menus don't erase history.
            if (m_bootstrapped) InvokeUI(script);
            else {
                std::lock_guard lock(m_uiMutex);
                if (m_pendingUI.size() >= 500) m_pendingUI.pop_front();
                m_pendingUI.push_back(std::move(script));
            }
        });
    } catch (const std::exception& e) {
        spdlog::error("Chronicle: message rejected: {}", e.what());
    } catch (...) {
        spdlog::error("Chronicle: message rejected");
    }
}

void Chronicle::OnPlayerInput(std::string_view payload)
{
    // The page sends {"text", "channel"}; older pages sent the bare text.
    std::string text(payload);
    std::string channel = "all";
    ChronicleSkyrimNet::Pick pick;
    if (!payload.empty() && payload.front() == '{') {
        const auto data = nlohmann::json::parse(payload, nullptr, false);
        if (data.is_object() && data.contains("text") && data["text"].is_string()) {
            text = data["text"].get<std::string>();
            if (data.contains("channel") && data["channel"].is_string()) channel = data["channel"].get<std::string>().substr(0, 32);
            // CHRON-46: "nearby", or the form id of the NPC picked in the chat bar.
            if (const auto it = data.find("to"); it != data.end()) {
                if (it->is_string() && it->get<std::string>() == "nearby") pick.nearby = true;
                else if (it->is_number_unsigned()) pick.actor = it->get<RE::FormID>();
            }
        }
    }
    if (!m_gameLoaded || m_hidden || text.empty() || text.size() > 8192) {
        spdlog::info("Chronicle: chat submit dropped (channel {}, {} chars, loaded={}, hidden={})",
            channel, text.size(), m_gameLoaded.load(), m_hidden.load());
        return;
    }
    // "/help", "/<mod command> ..." never go to SkyrimNet.
    if (ChronicleApi::RunCommand(text)) {
        spdlog::info("Chronicle: chat submit was a command ({} chars)", text.size());
        return;
    }
    spdlog::info("Chronicle: chat submit (channel {}, {} chars)", channel, text.size());
    SubmitChat(text, pick);
}

void Chronicle::SubmitChat(std::string_view text, ChronicleSkyrimNet::Pick pick)
{
    if (!m_gameLoaded || text.empty() || text.size() > 8192) return;
    SendMessage("player", PlayerDisplayName(), text);
    // Kept for mods that listen for it; SkyrimNet itself does not.
    if (auto* events = SKSE::GetModCallbackEventSource()) {
        SKSE::ModCallbackEvent event{
            RE::BSFixedString("SkyrimNet_PlayerInput"), RE::BSFixedString(std::string(text).c_str()), 0.0f, nullptr};
        events->SendEvent(&event);
    }
    ChronicleSkyrimNet::Send(text, m_skyrimNetSend, pick);
}

void Chronicle::OnConsoleCommand(std::string_view text)
{
    // Each outcome is logged so user logs show why a command did nothing.
    const auto shown = std::string(ChronicleUtf8::Cut(text, 200));
    if (!m_gameLoaded || m_hidden || text.empty() || text.size() > 8192) {
        spdlog::info("Chronicle: console command '{}' ignored (loaded={}, hidden={}, length={})",
            shown, m_gameLoaded.load(), m_hidden.load(), text.size());
        return;
    }
    std::string command(text);
    if (command.front() == '/') command.erase(0, 1);
    const auto factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::Script>();
    if (!factory) {
        spdlog::warn("Chronicle: console command '{}' failed: no script factory", shown);
        return;
    }
    std::unique_ptr<RE::Script> script(factory->Create());
    if (!script) {
        spdlog::warn("Chronicle: console command '{}' failed: could not create script", shown);
        return;
    }
    script->SetCommand(command);
    SendMessage("console", "", "> " + command);

    // Commands print synchronously into the console log; post what this one added.
    auto* log = RE::ConsoleLog::GetSingleton();
    const std::string before = log ? log->buffer.c_str() : "";
    CompileAndRun(script.get(), RE::PlayerCharacter::GetSingleton());
    const auto output = log ? ChronicleRuntime::ConsoleOutputSince(before, log->buffer.c_str()) : std::string{};
    const auto lines = ChronicleRuntime::ConsoleLines(output, 50, Language());
    for (const auto& line : lines) SendMessage("console", "", line);
    spdlog::info("Chronicle: console command '{}' run, {} output line(s)", shown, lines.size());
}

void Chronicle::ApplyNativeSettings(const nlohmann::json& settings)
{
    if (!settings.is_object() || !settings.at("general").is_object() ||
        !settings.at("window").is_object() || !settings.at("channels").is_object()) {
        throw std::runtime_error("Invalid settings structure");
    }
    const auto& general = settings.at("general");
    const bool hideMenus = general.value("hide_in_menus", true);
    const bool hidePhoto = general.value("hide_in_photo_mode", true);
    m_state.hideMenus = hideMenus;
    m_state.hidePhoto = hidePhoto;
    // Logged when it changes: once at load when on, then once per save that changes it.
    // On unless the file says off (CHRON-31): a file from before 1.4.24 has no such key.
    if (const bool hideDialogue = general.value("hide_in_dialogue", true); hideDialogue != m_state.hideDialogue) {
        spdlog::info("Chronicle: hide in conversations {} -> {}", m_state.hideDialogue ? "on" : "off", hideDialogue ? "on" : "off");
        m_state.hideDialogue = hideDialogue;
    }
    m_combatHits = general.value("combat_hits", true);
    m_dialogueRadius = ChronicleRuntime::NormalizeDialogueRadius(
        general.value("dialogue_radius", 0.0F));
    m_hideGameNotifications = general.value("hide_game_notifications", false);
    m_chatboxEnabled = general.value("enabled", true);
    m_language = static_cast<int>(ChronicleRuntime::ResolveLanguage(
        general.value("language", std::string("auto")), m_gameLanguage));
    DovahMenuModule::SetDescription(Text(ChronicleRuntime::Phrase::MenuDescription));
    const auto& channels = settings.at("channels");
    m_historyChannels.Apply(channels);
    if (const bool persist = general.value("persist_history", true); persist != m_persistHistory) {
        m_persistHistory = persist;
        // Off removes the file, as the page removes its own copy; on saves the lines kept meanwhile.
        if (!persist && m_historyProfile) HistoryWriter::Remove(HistoryWriter::PathFor(m_historyProfile));
        m_historyDirty = persist;
        SaveHistorySoon();
    }
    m_notificationChannel = !channels.contains("notification") || !channels.at("notification").is_object() ||
        channels.at("notification").value("enabled", true);
    std::vector<std::string> extraHudPaths;
    if (const auto it = settings.find("hud_subtitle_paths"); it != settings.end() && it->is_array()) {
        for (const auto& value : *it) {
            if (value.is_string()) extraHudPaths.push_back(value.get<std::string>());
        }
    }
    SubtitlePoller::GetSingleton().SetExtraHudPaths(std::move(extraHudPaths));
    SubtitlePoller::GetSingleton().SetHudCapture(settings.value("hud_subtitle_capture", true));
    auto key = [](std::string value, std::uint32_t fallback) -> std::uint32_t {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (value == "ENTER") return VK_RETURN;
        if (value.size() == 1 && std::isalnum(static_cast<unsigned char>(value[0]))) return static_cast<std::uint32_t>(value[0]);
        if (value.size() >= 2 && value[0] == 'F') {
            try { const auto n = std::stoi(value.substr(1)); if (n >= 1 && n <= 12) return VK_F1 + n - 1; } catch (...) {}
        }
        return fallback;
    };
    m_interactKey = key(general.value("interact_hotkey", std::string("F8")), VK_F8);
    m_settingsKey = key(general.value("config_hotkey", std::string("0")), '0');
    m_inputKey = key(general.value("input_hotkey", std::string("Enter")), VK_RETURN);
    m_launcherHotkey = ChronicleRuntime::LauncherHotkey(general.value("config_hotkey", std::string("0")));
    DovahMenuModule::SetHotkey(m_launcherHotkey);
    m_toggleKey = key(general.value("toggle_hotkey", std::string()), 0);  // 0 = no key
    if (const auto combo = ChronicleRuntime::ParsePadCombo(general.value("controller_combo", std::string("lb+y"))); true) {
        std::lock_guard lock(m_padMutex);
        if (!(combo == m_padGate.Combo())) {
            m_padGate.Set(combo);
            spdlog::info("Chronicle: controller combo {}", ChronicleRuntime::PadComboName(combo));
        }
    }
    // Remembered hidden state is restored from the settings file; otherwise
    // the current session's state is left as it is.
    m_rememberHidden = general.value("remember_hidden", true);
    if (m_rememberHidden) m_state.userHidden = general.value("user_hidden", false);
    ChronicleApi::SetEchoCommand(settings.value("debug_commands", false));
    const auto send = settings.contains("skyrimnet_send") && settings["skyrimnet_send"].is_string() ?
        ChronicleRuntime::ParseSkyrimNetSend(settings["skyrimnet_send"].get<std::string>()) : ChronicleRuntime::SkyrimNetSend::Dialogue;
    if (send != m_skyrimNetSend) spdlog::info("Chronicle: SkyrimNet send mode {}", ChronicleRuntime::SkyrimNetSendName(send));
    m_skyrimNetSend = send;
}

void Chronicle::ToggleUserHidden()
{
    m_state.userHidden = !m_state.userHidden;
    spdlog::info("Chronicle: {} with the show/hide hotkey", m_state.userHidden ? "hidden" : "shown");
    UpdateVisibility();
    // The UI saves the state when "Remember hidden state" is on.
    InvokeUI(m_state.userHidden ? "setUserHidden(true)" : "setUserHidden(false)");
}

bool Chronicle::OnHotkey(std::uint32_t scanCode, bool shift)
{
    // The host routes keys to JS once focused. Native keys acquire the focus
    // in the first place; otherwise a passive overlay cannot receive a hotkey.
    const auto key = MapVirtualKeyW(scanCode, MAPVK_VSC_TO_VK_EX);
    // Any thread: only atomics (m_gate*, published on the game thread) and the
    // UI host's focus calls are read here; everything else goes to the pump.
    // With a game menu or another mod's window holding the keyboard every key
    // passes (CHRON-21); the decision itself is ChronicleRuntime::DecideKey.
    auto& host = UiHost();
    const bool anyFocus = host.AnyFocus();
    ChronicleRuntime::KeyState state;
    state.bootstrapped = m_bootstrapped;
    state.loaded = m_gameLoaded;
    state.hidden = m_hidden;
    state.hostAvailable = host.Available();
    state.anyFocus = anyFocus;
    state.ownFocus = anyFocus && host.HasFocus();
    state.keysFree = m_gateKeysFree;
    state.dialogueOnly = m_gateDialogueOnly;
    state.userHidden = m_gateUserHidden;
    state.toggleKey = m_toggleKey;
    state.settingsKey = m_settingsKey;
    state.interactKey = m_interactKey;
    state.inputKey = m_inputKey;
    state.pageLayer = m_escapeLayer;
    state.menuOpening = m_menusOpening.load() > 0;
    using Action = ChronicleRuntime::KeyAction;
    const auto decision = ChronicleRuntime::DecideKey(key, shift, state);
    switch (decision) {
    case Action::Pass:
        return false;
    case Action::Keep:
        return true;
    case Action::Toggle:
        MainTask([this] { ToggleUserHidden(); });
        return true;
    case Action::ShowSettings:
        // The settings hotkey also brings a hidden Chronicle back (and opens
        // settings), so a forgotten show/hide key cannot leave it lost. Tasks run
        // in order: the view is visible again before the settings request.
        HoldKeyboard();
        MainTask([this] { if (m_state.userHidden) ToggleUserHidden(); });
        MainTask([this] { OpenFromKey("settings"); });
        return true;
    case Action::Unfocus:
        // Release natively too: if the view never receives keys, the close
        // hotkey/Escape must still return control to Skyrim. Letter/Enter
        // hotkeys are left to JS so typing in the input bar cannot close it.
        MainTask([this] { RequestUnfocus(); });
        return true;
    case Action::OpenSettings:
    case Action::OpenInteract:
    case Action::OpenInput: {
        const std::string action = decision == Action::OpenSettings ? "settings" :
            decision == Action::OpenInteract ? "interact" : "input";
        // Hold the keyboard at once. Focus() is asynchronous, so without this
        // the same Enter/F8 key could reach Skyrim before the view owns it.
        HoldKeyboard();
        MainTask([this, action] { OpenFromKey(action); });
        return true;
    }
    }
    return false;
}

void Chronicle::HoldKeyboard()
{
    m_captureSince = NowMs();
    m_captureArrived = false;
    m_keyboardCapture = true;
}

bool Chronicle::ShouldConsumeKeyboardInput()
{
    // Any thread, as OnHotkey. Only Chronicle's own window, or an opener still
    // waiting for focus while no menu has the keyboard, keeps keys from the game.
    if (!m_keyboardCapture) return false;
    const bool own = UiHost().HasFocus();
    // In a conversation Chronicle's window opens over it, so that counts as free here.
    const bool free = m_gateKeysFree || m_gateDialogueOnly;
    if (ChronicleRuntime::HoldsKeyboard(true, own, free, NowMs() - m_captureSince)) {
        if (own) m_captureArrived = true;
        return true;
    }
    if (m_keyboardCapture.exchange(false)) {
        // CHRON-56: after the window has closed (Escape reaches Magelight before
        // the pump hears of it) the keyboard simply goes back: nothing to log.
        using ChronicleRuntime::CaptureEnd;
        switch (ChronicleRuntime::CaptureEndReason(m_captureArrived.exchange(false), free)) {
        case CaptureEnd::WindowClosed:
            break;
        case CaptureEnd::MenuOpened:
            spdlog::info("Chronicle: keyboard handed back to the game (a menu has it)");
            break;
        case CaptureEnd::FocusLate:
            spdlog::info("Chronicle: keyboard handed back to the game (focus didn't arrive in time)");
            break;
        }
    }
    return false;
}

void Chronicle::OpenFromKey(const std::string& action)
{
    GameThread::Check();
    // A conversation alone leaves Chronicle's keys working (as before 1.4.19).
    const bool keysFree = m_gateKeysFree || m_gateDialogueOnly;
    if (m_hidden || !m_gameLoaded || !keysFree) {
        // Hidden, or a menu took the keyboard since the key: the key opens nothing
        // and the keyboard goes back to the game.
        m_keyboardCapture = false;
        return;
    }
    InvokeUI("nativeHotkey(" + Json(action) + ")");
}

bool Chronicle::OnPadButton(std::uint32_t code, bool pressed, bool down)
{
    using Step = ChronicleRuntime::PadComboGate::Step;
    std::lock_guard lock(m_padMutex);  // Set and Reset come from the game thread
    const auto step = m_padGate.OnButton(code, pressed, down);
    if (step == Step::Swallow) return true;
    if (step != Step::Fire) return false;
    // The interact key's rules: a loaded game, Chronicle shown, no view holding
    // input (an open Chronicle closes with B), no game menu, not the console.
    // Any thread: atomics and the UI host's focus only, as OnHotkey.
    auto& host = UiHost();
    if (!m_bootstrapped || m_hidden || !m_gameLoaded || !host.Available() || host.AnyFocus() || !(m_gateKeysFree || m_gateDialogueOnly)) return false;
    m_padGate.Swallow();
    if (!m_padComboLogged) {
        m_padComboLogged = true;
        spdlog::info("Chronicle: controller combo {} opened the chat window", ChronicleRuntime::PadComboName(m_padGate.Combo()));
    }
    MainTask([this] {
        if (!m_hidden && m_gameLoaded) InvokeUI("nativeHotkey(\"interact\", \"pad\")");
    });
    return true;
}

void Chronicle::OnSettingsChanged(std::string_view text)
{
    try {
        if (text.size() > 65536) throw std::runtime_error("Settings exceed 64 KB");
        const auto settings = nlohmann::json::parse(text);
        ApplyNativeSettings(settings);
        AtomicWrite(kSettingsPath, settings.dump(2));
        UpdateVisibility();
        InvokeUI("settingsSaveResult(true, 'settings.saved')");
    } catch (const std::exception& e) {
        spdlog::error("Chronicle: settings save failed: {}", e.what());
        InvokeUI("settingsSaveResult(false, 'settings.notSaved', " + Json(e.what()) + ")");
    }
}

void Chronicle::LoadHistory()
{
    const auto profile = profileId.load();
    if (!profile || profile == m_historyProfile) return;
    DropHistory();
    m_historyProfile = profile;
    ++m_historyGeneration;
    if (m_persistHistory) m_history.Replace(HistoryWriter::Load(HistoryWriter::PathFor(profile)));
    else HistoryWriter::Remove(HistoryWriter::PathFor(profile));
    m_historyAdopted = false;
    spdlog::info("Chronicle: history for profile {}: {} line(s), last id {}", profile, m_history.Size(), m_history.LastId());
    if (m_lineage.ShowsAll()) spdlog::info("Chronicle: the save has no history stretches (before 1.4.17, or a new character): every line shows");
    else spdlog::info("Chronicle: history follows this save: {} stretch(es), {} line(s) from other play folded away",
        m_lineage.Closed().size(), FoldedLines());
    DovahHubModule::PushReset();
    ChronicleApi::Dispatch(CHRONICLE_API::kMsgHistoryOpened, { { "character", std::to_string(profile) } });
}

void Chronicle::DropHistory()
{
    if (!m_historyProfile) return;
    SaveHistoryNow();
    m_history.Reset();
    m_historyProfile = 0;
    ++m_historyGeneration;
    m_historyDirty = false;
    m_historySaveQueued = false;
    DovahHubModule::PushReset();
}

void Chronicle::RecordHistory(ChronicleHistory::Line& line)
{
    if (!m_historyProfile || !m_historyChannels.Records(line.channel)) return;
    line.id = m_history.Add(line);
    DovahHubModule::PushLine(line);
    m_historyDirty = true;
    SaveHistorySoon();
}

void Chronicle::SaveHistorySoon()
{
    if (!m_persistHistory || !m_historyProfile || !m_historyDirty || m_historySaveQueued) return;
    m_historySaveQueued = true;
    // One copy per two seconds however fast lines arrive (combat).
    std::thread([generation = m_historyGeneration] {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        MainTask([generation] {
            auto* self = GetSingleton();
            if (generation != self->m_historyGeneration) return;  // another character or world since
            self->m_historySaveQueued = false;
            self->SaveHistoryNow();
        });
    }).detach();
}

void Chronicle::SaveHistoryNow()
{
    if (!m_persistHistory || !m_historyProfile || !m_historyDirty) return;
    m_historyDirty = false;
    HistoryWriter::Save(HistoryWriter::PathFor(m_historyProfile), m_history.Copy());
}

std::string Chronicle::HistoryPageJson(std::optional<std::int64_t> before, std::size_t limit) const
{
    const auto page = m_history.Before(before, limit, m_lineage);
    return Json({
        {"profile", m_historyProfile ? std::to_string(m_historyProfile) : ""},
        {"lines", ChronicleHistory::LinesToJson(page.lines)},
        {"more", page.more},
        {"colours", m_historyChannels.Colours()},
        {"language", std::string(ChronicleRuntime::LanguageCode(Language()))}
    });
}

// The page's lines from before history was kept natively, offered once per
// character when the native list is empty.
void Chronicle::OnHistoryImport(std::string_view text)
{
    try {
        if (text.size() > 4 * 1024 * 1024) throw std::runtime_error("over 4 MB");
        const auto data = nlohmann::json::parse(text);
        const auto profile = data.value("profile", std::string());
        if (!ChronicleHistory::ShouldAdopt(m_history.Empty(), m_historyAdopted, m_historyProfile, profile)) return;
        m_historyAdopted = true;
        std::vector<ChronicleHistory::Line> lines;
        for (auto& line : ChronicleHistory::LinesFromJson(data.value("lines", nlohmann::json::array()))) {
            if (m_historyChannels.Records(line.channel)) lines.push_back(std::move(line));
        }
        if (lines.empty()) return;
        m_history.Replace(std::move(lines));
        spdlog::info("Chronicle: adopted {} history line(s) from the page for profile {}", m_history.Size(), profile);
        m_historyDirty = true;
        SaveHistorySoon();
        DovahHubModule::PushReset();
    } catch (const std::exception& e) {
        spdlog::warn("Chronicle: page history not adopted: {}", e.what());
    }
}

void Chronicle::OnHistoryCleared(std::string_view profile)
{
    if (!m_historyProfile || profile != std::to_string(m_historyProfile)) return;
    m_history.Clear();
    m_historyAdopted = true;
    m_historyDirty = false;
    HistoryWriter::Remove(HistoryWriter::PathFor(m_historyProfile));
    spdlog::info("Chronicle: history cleared for profile {}", m_historyProfile);
    DovahHubModule::PushReset();
    // Every copy of the page shows native's list, now empty (CHRON-52: the
    // Magelight HUD no longer takes lines from the panel).
    PublishRuntime();
}

void Chronicle::ExportHistory(std::string_view text)
{
    try {
        if (text.size() > 4 * 1024 * 1024) throw std::runtime_error("Export exceeds 4 MB");
        const auto base = ChronicleLogDirectory().value_or(kSettingsPath.parent_path());
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        const auto path = base / "Chronicle-exports" / ("history-" + std::to_string(stamp) + ".txt");
        AtomicWrite(path, ChronicleUtf8::ReplaceInvalid(text).value);
        // CHRON-48: the loaded save's kept lines as a story, beside the plain text.
        if (m_historyProfile) {
            auto story = path;
            story.replace_extension(".md");
            const auto lines = m_history.Before(std::nullopt, ChronicleHistory::kMaxLines, m_lineage).lines;
            AtomicWrite(story, ChronicleHistory::MarkdownStory(lines, PlayerDisplayName()));
        }
        InvokeUI("saveResult(true, 'export.done', " + Json(path.string()) + ")");
    } catch (const std::exception& e) {
        InvokeUI("saveResult(false, 'export.failed', " + Json(e.what()) + ")");
    }
}

void Chronicle::Diagnostics()
{
    InvokeUI("diagnosticsResult(" + Json({
        {"version", CHRONICLE_VERSION}, {"bridge", m_bootstrapped.load()}, {"gameLoaded", m_gameLoaded.load()},
        {"visible", !m_hidden}, {"focus", UiHost().HasFocus()},
        {"poller", SubtitlePoller::GetSingleton().IsRunning()}, {"messages", m_messageCount},
        {"lastSubtitle", m_lastSubtitle}, {"api", UiHost().ApiVersion()}, {"host", UiHost().Name()},
        {"hudPath", SubtitlePoller::GetSingleton().LastHudPath()},
        {"settingsFile", kSettingsPath.string()},
        {"historyLines", m_history.Size()}, {"historyKb", (m_history.Bytes() + 1023) / 1024},
        {"historyFile", m_historyProfile && m_persistHistory ? HistoryWriter::PathFor(m_historyProfile).string() : std::string{}},
        {"subscribers", ChronicleApi::SubscriberCount()}, {"commands", ChronicleApi::CommandPrefixes()},
        {"lastSpeakerFormId", m_lastSpeakerFormId ? fmt::format("{:08X}", m_lastSpeakerFormId) : std::string{}},
        {"lastOwnerQuest", m_lastOwnerQuest}
    }) + ")");
}

void Chronicle::AskPageSelfTest(std::uint64_t token)
{
    InvokeUI("if (typeof chronicleSelfTest === 'function') chronicleSelfTest(" + std::to_string(token) + ")");
}

void Chronicle::FlushPendingUI()
{
    if (!m_bootstrapped) return;
    std::deque<std::string> pending;
    {
        std::lock_guard lock(m_uiMutex);
        pending.swap(m_pendingUI);
    }
    for (const auto& script : pending) InvokeUI(script);
}

bool Chronicle::IsDuplicate(std::string_view channel, std::string_view speaker, std::string_view message)
{
    std::lock_guard lock(m_dedupMutex);
    const auto now = std::chrono::steady_clock::now();
    if (m_lastMessage && now - m_lastMessage->time < std::chrono::milliseconds(500) &&
        m_lastMessage->channel == channel && m_lastMessage->speaker == speaker && m_lastMessage->message == message) return true;
    m_lastMessage = LastMessage{std::string(channel), std::string(speaker), std::string(message), now};
    return false;
}

void Chronicle::InvokeUI(std::string_view script)
{
    // The page is driven from the game thread, so calls reach it in order.
    // A caller on another thread hands the script to the pump instead.
    if (!GameThread::IsCurrent()) {
        static std::atomic<bool> told{ false };
        if (!told.exchange(true)) spdlog::info("Chronicle: a page update came from thread {}; it goes through the pump", GetCurrentThreadId());
        GameThread::Post([copy = std::string(script)] { GetSingleton()->InvokeUI(copy); });
        return;
    }
    if (UiHost().ViewValid() && m_viewReady) {
        const std::string terminated(script);
        UiHost().Invoke(terminated.c_str());
    }
}
