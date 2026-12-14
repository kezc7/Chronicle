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

#pragma once

#include "PCH.h"
#include "RuntimePolicy.h"
#include "UiHost.h"
#include "History.h"
#include "SkyrimNet.h"

// Documents\My Games\Skyrim Special Edition\SKSE. SKSE::log::log_directory()
// alone resolves to My Games\Skyrim.INI\SKSE on 1.6.1170 (see MyGamesFolder).
inline std::optional<std::filesystem::path> ChronicleLogDirectory()
{
    auto dir = SKSE::log::log_directory();
    if (!dir) return dir;
    const auto myGames = dir->parent_path();
    return myGames.parent_path() / ChronicleRuntime::MyGamesFolder(myGames.filename().native()) / L"SKSE";
}

// The player's in-game name for player lines, matching combat lines. Main thread.
inline std::string PlayerDisplayName()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* name = player ? player->GetDisplayFullName() : nullptr;
    return name && name[0] != '\0' ? name : "Player";
}

class Chronicle
{
public:
    static Chronicle* GetSingleton()
    {
        static Chronicle instance;
        return &instance;
    }

    Chronicle(const Chronicle&) = delete;
    Chronicle& operator=(const Chronicle&) = delete;

    void OnDataLoaded();
    void OnPreLoadGame();
    void OnPostLoadGame();
    void OnWorldReady();
    void Tick();
    void PollMenuFramework();
    void Bootstrap();
    void ReplayPage(std::uint64_t page);  // game thread: a page the host loaded again (CHRON-30)
    void Diagnostics();
    void ExportHistory(std::string_view text);
    // ANY thread (input arrives on Magelight's present thread in some load
    // orders). Returns true when the keyboard event belongs to Chronicle and
    // should not continue into Skyrim's input pipeline. Reads only atomics and
    // the UI host's focus (any-thread calls); acts through the pump.
    bool OnHotkey(std::uint32_t scanCode, bool shift);
    // ANY thread, as OnHotkey. True for the controller combo's press, which
    // opens the chat window and is kept from the game.
    bool OnPadButton(std::uint32_t code, bool pressed, bool down);
    // The combo from the settings ("LB+Y", or "off"), for the self-test.
    std::string PadComboName()
    {
        std::lock_guard lock(m_padMutex);
        return ChronicleRuntime::PadComboName(m_padGate.Combo());
    }
    // Any thread: keep this keyboard event from the game (Chronicle's window has
    // the keyboard, or an opener waits for focus while no menu has it).
    bool ShouldConsumeKeyboardInput();
    bool ShowCombatHits() const { return m_combatHits.load(); }
    float DialogueRadius() const { return m_dialogueRadius.load(); }
    // A line Chronicle writes itself, in the chosen language (game text is already localized).
    std::string Text(ChronicleRuntime::Phrase a_phrase, std::string_view a_value = {}) const
    {
        return ChronicleRuntime::Phrased(Language(), a_phrase, a_value);
    }
    ChronicleRuntime::Lang Language() const { return static_cast<ChronicleRuntime::Lang>(m_language.load()); }
    // Hide the game's own notification only when Chronicle will visibly show it.
    bool ShouldHideGameNotification() const
    {
        return m_hideGameNotifications.load() && m_chatboxEnabled.load() &&
               m_notificationChannel.load() && m_gameLoaded.load() && !m_hidden.load();
    }
    std::atomic<std::uint64_t> profileId{ 0 };

    // Any thread. a_attribution carries what capture knows about the speaker
    // and topic, for Chronicle_API.h subscribers and the history.
    // a_world: the world revision the line was captured in (CHRON-51); a line
    // from an earlier world is dropped. The default is the world now.
    void SendMessage(std::string_view a_channel,
                     std::string_view a_speaker,
                     std::string_view a_message,
                     ChronicleHistory::Attribution a_attribution = {},
                     std::uint64_t a_world = ChronicleRuntime::kCurrentWorld);
    // Game thread. The line goes to the box and on to SkyrimNet, as typing it would.
    void SubmitChat(std::string_view a_text, ChronicleSkyrimNet::Pick a_pick = {});

    void OnMenuOpenClose(std::string_view a_menuName, bool a_opening);
    // Game thread. DovahHub's open/close messages and the tick's IsOpen check.
    void OnDovahHubOpen(bool a_open);
    // Game thread. DovahMenu's entry: show the box and open its input bar.
    void OpenFromLauncher();

    // Called when any game menu opens so we can release focus and close the input bar.
    void ForceCloseInput();

    bool IsGameLoaded() const { return m_gameLoaded.load(); }
    // Any thread (CHRON-53): a menu opened; the game thread lowers the count once
    // it has handled the menu and republished the gate.
    void NoteMenuOpening() { ++m_menusOpening; }
    void MenuOpeningHandled() { if (m_menusOpening.load() > 0) --m_menusOpening; }

    // Called by JS listener callbacks (bare function pointers — no captures)
    void OnPlayerInput(std::string_view a_text);
    void OnConsoleCommand(std::string_view a_command);
    void OnSettingsChanged(std::string_view a_json);

    // The per-character history behind Chronicle's DovahHub tab (game thread).
    std::string HistoryPageJson(std::optional<std::int64_t> a_before, std::size_t a_limit) const;
    void OnHistoryImport(std::string_view a_json);
    void OnHistoryCleared(std::string_view a_profile);
    void DropHistory();  // load boundary or co-save revert: save what is pending, then forget it

    // For Chronicle_API.h (game thread unless noted).
    const ChronicleHistory::List& History() const { return m_history; }
    // Which of the character's lines the loaded save went through (CHRON-18).
    const ChronicleHistory::Lineage& HistoryLineage() const { return m_lineage; }
    // Co-save, game thread. Load: the save's list (nullopt: a save from before
    // 1.4.17, every line shows). Save: the list to keep. Revert: forget it.
    void OnLineageLoaded(std::optional<std::vector<ChronicleHistory::Lineage::Range>> a_ranges);
    std::vector<ChronicleHistory::Lineage::Range> LineageForSave() const;
    // Lines kept but not shown because the loaded save never saw them.
    std::size_t FoldedLines() const;
    bool HistoryOpen() const { return m_historyProfile != 0; }
    bool IsVisible() const { return !m_hidden.load(); }  // any thread
    void SetApiHidden(bool a_hidden);

    // For the self-test (game thread).
    std::uint64_t HistoryProfile() const { return m_historyProfile; }
    bool KeepsHistory() const { return m_persistHistory; }
    bool ListenersReady() const { return m_viewReady.load(); }
    bool Bootstrapped() const { return m_bootstrapped; }
    std::uint64_t WorldRevision() const { return m_worldRevision.load(); }
    // DovahMenu's key for the entry, from the settings ("Shift+0").
    const std::string& LauncherHotkey() const { return m_launcherHotkey; }
    // The page answers through its "selfTestReply" listener with this token.
    void AskPageSelfTest(std::uint64_t a_token);

private:
    Chronicle() = default;

    void RegisterEventSinks();
    void InitUiHost();          // called on kDataLoaded — resolves the host + creates the view
    void OnViewReady();         // called by DOM-ready callback — registers JS listeners
    void FlushPendingUI();
    void RequestFocus();
    void RequestUnfocus();
    void SetEscapeLayer(bool open);  // game thread: a list or menu over the window opened or closed (CHRON-32, CHRON-57)
    void OnPointerSeen(bool press);  // game thread: the page saw its first mouse event of this window (CHRON-56)
    void EndPointerWatch();          // game thread: an open window ends
    void SetPadStyle(bool navigation);  // game thread: the page's pad style on Magelight (CHRON-43)
    void ToggleUserHidden();
    void UpdateVisibility();
    void PublishInputGate();    // game thread: the snapshot OnHotkey and OnPadButton read
    void HoldKeyboard();        // any thread: an opener keeps keys until focus arrives (kCaptureGraceMs)
    void OpenFromKey(const std::string& a_action);  // game thread: the page's nativeHotkey, or the keyboard back
    void PublishRuntime();
    std::string RuntimeScript() const;
    nlohmann::json ReadSettingsFile(bool firstRead, std::string& warning);
    std::string BootstrapScript(const nlohmann::json& settings, const std::string& warning) const;
    void ApplyNativeSettings(const nlohmann::json& settings);
    void LoadHistory();
    void RecordHistory(ChronicleHistory::Line& a_line);  // sets a_line.id when kept
    void SaveHistorySoon();
    void SaveHistoryNow();

    bool IsDuplicate(std::string_view a_channel, std::string_view a_speaker, std::string_view a_message);
    void InvokeUI(std::string_view a_js);

    std::atomic<bool> m_hidden{ true };
    std::atomic<bool> m_gameLoaded{ false };  // set true by OnPostLoadGame
    std::atomic<bool> m_viewReady{ false };

    std::mutex m_uiMutex;
    std::deque<std::string> m_pendingUI;
    // Runtime state is only accessed on Skyrim's main thread.
    ChronicleRuntime::State m_state;
    bool m_menuFrameworkOpen{ false };
    bool m_dovahHubOpen{ false };
    // A DovahMenu open waiting for Chronicle to be visible again (game thread).
    std::chrono::steady_clock::time_point m_launcherOpenUntil{};
    std::atomic<std::uint64_t> m_focusRevision{ 0 };
    std::atomic<bool> m_keyboardCapture{ false };
    std::atomic<bool> m_combatHits{ true };
    std::atomic<float> m_dialogueRadius{ 0.0F };
    std::atomic<int> m_language{ 0 };  // ChronicleRuntime::Lang
    std::string m_gameLanguage;        // Skyrim's sLanguage, read once at data load
    std::atomic<bool> m_hideGameNotifications{ false };
    std::atomic<bool> m_chatboxEnabled{ true };
    std::atomic<bool> m_notificationChannel{ true };
    std::atomic<std::uint64_t> m_worldRevision{ 0 };
    bool m_hadFocus{ false };   // Focus() succeeded for the current interaction
    bool m_focusSeen{ false };  // HasFocus() has reported it since then
    // CHRON-56: whether a mouse event reached the page during the open window,
    // logged for the first few windows of a session (game thread).
    bool m_pointerSeen{ false };
    int m_pointerLogs{ 0 };
    std::chrono::steady_clock::time_point m_focusGrantedAt;
    std::atomic<bool> m_bootstrapped{ false };
    // Read by the input sink on whatever thread input arrives on, so atomic.
    std::atomic<std::uint32_t> m_interactKey{ VK_F8 };
    std::atomic<std::uint32_t> m_settingsKey{ '0' };
    std::atomic<std::uint32_t> m_inputKey{ VK_RETURN };
    std::atomic<std::uint32_t> m_toggleKey{ 0 };  // show/hide hotkey; 0 = none
    // What the input sink may know of the game thread's state: published by
    // PublishInputGate on the game thread, read from any thread. The menu set
    // and the game's UI are never read from the input thread.
    std::atomic<bool> m_gateKeysFree{ false };    // no game menu or other window has the keyboard (State::KeysFree)
    std::atomic<bool> m_gateDialogueOnly{ false }; // only a conversation has it (State::DialogueOnly)
    std::atomic<std::int64_t> m_captureSince{ 0 }; // steady ms when m_keyboardCapture was last set
    std::atomic<bool> m_captureArrived{ false };   // the window had the keyboard since then (CHRON-56)
    std::atomic<bool> m_gateUserHidden{ false };
    std::atomic<bool> m_escapeLayer{ false };  // read by the input sink on any thread
    std::atomic<int> m_menusOpening{ 0 };  // menus opened, not yet handled on the game thread (CHRON-53)
    std::mutex m_padMutex;                         // m_padGate: the input thread and the game thread
    std::string m_launcherHotkey{ "Shift+0" };   // game thread
    ChronicleRuntime::PadComboGate m_padGate;    // game thread
    bool m_padComboLogged{ false };
    std::atomic<bool> m_rememberHidden{ true };
    ChronicleRuntime::SkyrimNetSend m_skyrimNetSend{ ChronicleRuntime::SkyrimNetSend::Dialogue };  // game thread
    std::string m_lastSubtitle;
    std::uint32_t m_lastSpeakerFormId{ 0 };  // of the last NPC line, for Diagnostics
    std::string m_lastOwnerQuest;
    std::uint64_t m_messageCount{ 0 };

    struct LastMessage
    {
        std::string channel;
        std::string speaker;
        std::string message;
        std::chrono::steady_clock::time_point time;
    };
    std::optional<LastMessage> m_lastMessage;
    ChronicleRuntime::EchoFilter m_echoFilter;  // game thread
    std::mutex m_dedupMutex;

    // History: game thread only.
    ChronicleHistory::List m_history;
    ChronicleHistory::Lineage m_lineage;     // set by the co-save load before the world is ready
    ChronicleHistory::ChannelFilter m_historyChannels;
    std::uint64_t m_historyProfile{ 0 };     // the character m_history belongs to; 0 = none loaded
    std::uint64_t m_historyGeneration{ 0 };  // bumped whenever m_history changes owner
    bool m_historyAdopted{ false };          // the page's old lines were offered for this character
    bool m_historyDirty{ false };
    bool m_historySaveQueued{ false };
    bool m_persistHistory{ true };
};
