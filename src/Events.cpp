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

#include "Events.h"
#include "Chronicle.h"
#include "GameThread.h"

// ANY_THREAD: input is dispatched on Magelight's present thread in some load
// orders, and whether to keep a key from the game must be answered here. Only
// the input event and Chronicle's atomics are read (OnHotkey, OnPadButton);
// the work itself goes to the pump.
//
// CHRON-53: only the events Chronicle claims are kept from the game, and the
// rest of the batch goes on. A claimed button event is emptied (no value, no
// hold time: neither pressed, down nor up), so the sinks after Chronicle pass
// over it; stopping the batch would drop every other key and button in it.
namespace
{
    void Claim(RE::ButtonEvent* a_button)
    {
        a_button->GetRuntimeData().value = 0.0F;  // CommonLibSSE-NG 7.0.0 keeps these behind GetRuntimeData
        a_button->GetRuntimeData().heldDownSecs = 0.0F;
    }
}

RE::BSEventNotifyControl ChronicleInputSink::ProcessEvent(RE::InputEvent* const* events,
    RE::BSTEventSource<RE::InputEvent*>*)
{
    if (events) for (auto* event = *events; event; event = event->next) {
        auto* button = event->AsButtonEvent();
        if (button && button->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
            // Only the combo's own press is kept from the game; everything else on the pad passes.
            if (Chronicle::GetSingleton()->OnPadButton(button->GetIDCode(), button->IsPressed(), button->IsDown())) Claim(button);
            continue;
        }
        if (button && button->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
            auto* chronicle = Chronicle::GetSingleton();
            bool claim = chronicle->ShouldConsumeKeyboardInput();
            if (button->IsDown()) {
                claim = chronicle->OnHotkey(button->GetIDCode(), (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) || claim;
            }
            if (claim) Claim(button);
        }
    }
    return RE::BSEventNotifyControl::kContinue;
}

namespace
{
    constexpr std::array<const char*, 4> kDefaultHudSubtitlePaths = {
        "_root.HUDMovieBaseInstance.SubtitleTextHolder.SubtitleText.text",
        "_root.HUDMovieBaseInstance.SubtitleTextHolder.SubtitleText.htmlText",
        "_root.HUDMovieBaseInstance.subtitleTextHolder.subtitleText.text",
        "_root.HUDMovieBaseInstance.subtitleTextHolder.subtitleText.htmlText",
    };

    std::string DisplayName(RE::TESObjectREFR* a_ref, std::string_view a_fallback)
    {
        if (a_ref) {
            if (const auto* name = a_ref->GetDisplayFullName(); name && name[0] != '\0') {
                return name;
            }
        }
        return std::string(a_fallback);
    }

    // -1 when it cannot be read: no speaker, or Skyrim is between player instances.
    float DistanceToPlayer(RE::TESObjectREFR* a_speaker)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_speaker || !player) {
            return -1.0F;
        }
        const auto speakerPosition = a_speaker->GetPosition();
        const auto playerPosition = player->GetPosition();
        const auto dx = speakerPosition.x - playerPosition.x;
        const auto dy = speakerPosition.y - playerPosition.y;
        const auto dz = speakerPosition.z - playerPosition.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    // A line whose distance cannot be read is kept rather than dropped.
    bool IsWithinDialogueRadius(float a_distance, float a_radius)
    {
        return a_distance < 0.0F || ChronicleRuntime::WithinDialogueRadius(a_distance, a_radius);
    }

    // "Skyrim.esm|0x0A2C8E"; "" for forms made at runtime (no file).
    std::string FormKey(const RE::TESForm* a_form)
    {
        const auto* file = a_form ? a_form->GetFile(0) : nullptr;
        if (!file || a_form->IsDynamicForm()) {
            return {};
        }
        const auto id = a_form->GetFormID();
        const auto local = file->IsLight() ? id & 0xFFF : id & 0xFFFFFF;
        return fmt::format("{}|0x{:06X}", file->GetFilename(), local);
    }

    // DovahHub Talk's classification of a topic, so its lines read the same.
    std::string TopicKind(const RE::TESTopicInfo* a_info, bool a_toPlayer)
    {
        const auto* topic = a_info ? a_info->parentTopic : nullptr;
        if (!topic) return {};
        using S = RE::DIALOGUE_DATA::Subtype;
        switch (topic->data.subtype.get()) {
        case S::kRumors: return "rumour";
        case S::kHello: return a_toPlayer ? "greeting" : std::string{};
        case S::kIdle: return "chatter";
        case S::kCustom:
        case S::kUnk3:
        case S::kForceGreet:
        case S::kScene:
        case S::kSharedInfo:
        case S::kAgree:
        case S::kRefuse:
        case S::kFollow:
        case S::kShowRelationships:
        case S::kGift:
        case S::kAskGift:
        case S::kFavor:
        case S::kAskFavor:
            {
                if (!a_toPlayer) return "overheard";
                const auto* quest = topic->ownerQuest;
                const bool questLine = quest && quest->GetType() != RE::QUEST_DATA::Type::kNone &&
                    quest->GetFullName() && *quest->GetFullName();
                return questLine ? "quest" : "conversation";
            }
        default:
            return {};
        }
    }

    // Speaker and topic of a subtitle the SubtitleManager is showing. Game thread.
    ChronicleHistory::Attribution Attribute(RE::TESObjectREFR* a_speaker, float a_distance)
    {
        ChronicleHistory::Attribution attribution;
        attribution.distance = a_distance;
        if (!a_speaker) {
            return attribution;
        }
        attribution.speakerFormId = a_speaker->GetFormID();
        attribution.speakerBase = FormKey(a_speaker->GetBaseObject());
        const auto infoId = TopicInfoEventSink::GetSingleton().Current(attribution.speakerFormId);
        const auto* info = infoId ? RE::TESForm::LookupByID<RE::TESTopicInfo>(infoId) : nullptr;
        if (info && info->parentTopic) {
            const auto* topics = RE::MenuTopicManager::GetSingleton();
            const auto handle = a_speaker->GetHandle();
            const bool toPlayer = topics && (topics->speaker == handle || topics->lastSpeaker == handle);
            attribution.topicKind = TopicKind(info, toPlayer);
            attribution.ownerQuest = FormKey(info->parentTopic->ownerQuest);
        }
        return attribution;
    }
}

RE::BSEventNotifyControl TopicInfoEventSink::ProcessEvent(
    const RE::TESTopicInfoEvent* a_event,
    RE::BSTEventSource<RE::TESTopicInfoEvent>*)
{
    if (a_event && a_event->speakerRef) {
        const auto speaker = a_event->speakerRef->GetFormID();
        const auto info = a_event->topicInfoFormID;
        const bool begin = a_event->type.get() == RE::TESTopicInfoEvent::TopicInfoEventType::kTopicBegin;
        GameThread::Post([this, speaker, info, begin, epoch = m_epoch.load()] {
            if (epoch != m_epoch) return;
            if (begin) {
                m_speaking[speaker] = info;
            } else if (const auto it = m_speaking.find(speaker); it != m_speaking.end() && it->second == info) {
                m_speaking.erase(it);
            }
        });
    }
    return RE::BSEventNotifyControl::kContinue;
}

RE::FormID TopicInfoEventSink::Current(RE::FormID a_speaker) const
{
    const auto it = m_speaking.find(a_speaker);
    return it != m_speaking.end() ? it->second : 0;
}

void TopicInfoEventSink::Clear()
{
    ++m_epoch;
    m_speaking.clear();
}

void SubtitlePoller::SetExtraHudPaths(std::vector<std::string> paths)
{
    m_extraHudPaths.clear();
    for (auto& path : paths) {
        if (path.empty() || path.size() > 256) continue;
        if (std::find(kDefaultHudSubtitlePaths.begin(), kDefaultHudSubtitlePaths.end(), path) !=
            kDefaultHudSubtitlePaths.end()) continue;
        if (std::find(m_extraHudPaths.begin(), m_extraHudPaths.end(), path) == m_extraHudPaths.end()) {
            m_extraHudPaths.push_back(std::move(path));
        }
        if (m_extraHudPaths.size() >= 32) break;
    }
    spdlog::info("Chronicle: {} additional HUD subtitle path(s) configured", m_extraHudPaths.size());
}

void SubtitlePoller::SetHudCapture(bool enabled)
{
    if (m_hudCapture.exchange(enabled) != enabled || !enabled) {
        spdlog::info("Chronicle: HUD subtitle capture {}", enabled ? "enabled" : "disabled by hud_subtitle_capture");
    }
}

// Menu events can come on another thread (Magelight's present thread): the
// name is copied here and the menu is handled on the game thread.
RE::BSEventNotifyControl MenuEventSink::ProcessEvent(
    const RE::MenuOpenCloseEvent* a_event,
    RE::BSTEventSource<RE::MenuOpenCloseEvent>*)
{
    if (!a_event) {
        return RE::BSEventNotifyControl::kContinue;
    }
    // The key gate closes now, not a pump frame later: an Enter on a message
    // box's first frame is the menu's (CHRON-53). Only an atomic is touched here.
    const bool opening = a_event->opening;
    if (opening) Chronicle::GetSingleton()->NoteMenuOpening();
    GameThread::Post([menuName = std::string(a_event->menuName.c_str()), opening] {
        auto* chronicle = Chronicle::GetSingleton();
        // Keep a fallback start path for unusual load sequences. "HUD Menu" never
        // fires MenuOpenCloseEvent (it is always-open), so normal startup begins
        // from OnPostLoadGame instead.
        if (chronicle->IsGameLoaded() && !SubtitlePoller::GetSingleton().IsRunning()) {
            spdlog::info("Chronicle: first post-load menu event '{}' — starting subtitle poller", menuName);
            SubtitlePoller::GetSingleton().Start();
        }
        chronicle->OnMenuOpenClose(menuName, opening);
        if (opening) chronicle->MenuOpeningHandled();  // the gate now says what this menu takes
    });
    return RE::BSEventNotifyControl::kContinue;
}

namespace
{
    // The mod events Chronicle reads; anything else isn't posted at all.
    bool ChronicleModEvent(std::string_view name)
    {
        return name.starts_with("SkyrimNet_") || name.starts_with("MinAI_") || name.starts_with("Mantella_") ||
               name.starts_with("Chronicle_");
    }

    // Game thread: one mod event, copied by SkyrimNetEventSink.
    void HandleModEvent(std::string_view eventName, const std::string& strArg, std::uint64_t world)
    {
    GameThread::Check();

    const bool isDialogueLine =
        eventName == "SkyrimNet_DialogueLine" ||
        eventName == "SkyrimNet_CharacterLine" ||
        eventName == "MinAI_DialogueLine" ||
        eventName == "Mantella_DialogueLine" ||
        eventName == "Chronicle_DialogueLine";
    const bool isNarratorLine =
        eventName == "SkyrimNet_NarratorLine" ||
        eventName == "MinAI_NarratorLine" ||
        eventName == "Mantella_NarratorLine" ||
        eventName == "Chronicle_NarratorLine";

    if (isDialogueLine) {
        // Expected format: "SpeakerName|DialogueText"
        auto sep = strArg.find('|');
        if (sep != std::string::npos) {
            Chronicle::GetSingleton()->SendMessage("skyrimnet", strArg.substr(0, sep), strArg.substr(sep + 1), {}, world);
        } else {
            Chronicle::GetSingleton()->SendMessage("skyrimnet", "", strArg, {}, world);
        }
    } else if (isNarratorLine) {
        // Narrator lines — never attributed to Player
        auto* chronicle = Chronicle::GetSingleton();
        chronicle->SendMessage("narrator", chronicle->Text(ChronicleRuntime::Phrase::Narrator), strArg, {}, world);
    } else if (eventName == "SkyrimNet_Notification" ||
               eventName == "Chronicle_Notification") {
        Chronicle::GetSingleton()->SendMessage("notification", "", TranslateCapturedText(strArg), {}, world);
    } else if (eventName == "SkyrimNet_Combat" ||
               eventName == "SkyrimNet_CombatEvent" ||
               eventName == "Chronicle_Combat") {
        Chronicle::GetSingleton()->SendMessage("combat", Chronicle::GetSingleton()->Text(ChronicleRuntime::Phrase::Combat), strArg, {}, world);
    } else if (eventName == "SkyrimNet_SpeechStarted" ||
               eventName == "SkyrimNet_SpeechComplete") {
        // Modern SkyrimNet builds send speech metadata as JSON. Accept both
        // the top-level payload and the nested { data: "..." } form.
        try {
            auto payload = nlohmann::json::parse(strArg);
            if (payload.contains("data") && payload["data"].is_string()) {
                payload = nlohmann::json::parse(payload["data"].get<std::string>());
            }

            auto text = payload.value("fullText", std::string{});
            if (text.empty()) {
                text = payload.value("text", std::string{});
            }
            auto speaker = payload.value("speakerName", std::string{});
            if (speaker.empty()) {
                speaker = payload.value("speaker", std::string{});
            }
            if (!text.empty()) {
                Chronicle::GetSingleton()->SendMessage("skyrimnet", speaker, text, {}, world);
            }
        } catch (const std::exception& e) {
            spdlog::debug("Chronicle: ignored non-JSON SkyrimNet speech event: {}", e.what());
        }
    } else if (eventName == "SkyrimNet_PlayerInput") {
        // Same speaker as OnPlayerInput, so the echo of our own event is deduplicated.
        Chronicle::GetSingleton()->SendMessage("player", PlayerDisplayName(), strArg, {}, world);
    }
    }
}

// Mod events come on Papyrus's threads: the two strings are copied here and
// handled on the game thread.
RE::BSEventNotifyControl SkyrimNetEventSink::ProcessEvent(
    const SKSE::ModCallbackEvent* a_event,
    RE::BSTEventSource<SKSE::ModCallbackEvent>*)
{
    if (!a_event || !ChronicleModEvent(a_event->eventName.c_str())) {
        return RE::BSEventNotifyControl::kContinue;
    }
    // The world it was sent in goes with it, and no game loaded means no line (CHRON-51).
    auto* chronicle = Chronicle::GetSingleton();
    if (!chronicle->IsGameLoaded()) return RE::BSEventNotifyControl::kContinue;
    const auto world = chronicle->WorldRevision();
    GameThread::Post([name = std::string(a_event->eventName.c_str()), arg = std::string(a_event->strArg.c_str()), world] {
        auto* self = Chronicle::GetSingleton();
        if (!ChronicleRuntime::SameWorld(world, self->WorldRevision(), self->IsGameLoaded())) {
            spdlog::info("Chronicle: mod event '{}' dropped: a game was loaded since it was sent", name);
            return;
        }
        HandleModEvent(name, arg, world);
    });
    return RE::BSEventNotifyControl::kContinue;
}

namespace
{
    // Game thread: a hit the player gave or took (CombatEventSink).
    void HandleHit(RE::TESObjectREFR* target, RE::TESObjectREFR* cause)
    {
    GameThread::Check();
    using ChronicleRuntime::Phrase;
    auto* chronicle = Chronicle::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !chronicle->ShowCombatHits()) return;

    // Hits stay player-only; follower hits would flood the channel.
    if (target == player && cause != player) {
        chronicle->SendMessage(
            "combat", DisplayName(cause, chronicle->Text(Phrase::Enemy)),
            chronicle->Text(Phrase::Hit, DisplayName(player, chronicle->Text(Phrase::Player))));
    } else if (cause == player && target != player) {
        chronicle->SendMessage(
            "combat", DisplayName(player, chronicle->Text(Phrase::Player)),
            chronicle->Text(Phrase::Hit, DisplayName(target, chronicle->Text(Phrase::Target))));
    }
    }
}

// Hit events come on worker threads. Only the player's hits are posted: the
// references are compared as pointers here (nothing of them is read) and held
// by NiPointer until the game thread has handled them.
RE::BSEventNotifyControl CombatEventSink::ProcessEvent(
    const RE::TESHitEvent* a_event,
    RE::BSTEventSource<RE::TESHitEvent>*)
{
    if (!a_event || !Chronicle::GetSingleton()->ShowCombatHits()) {
        return RE::BSEventNotifyControl::kContinue;
    }
    const RE::TESObjectREFR* player = RE::PlayerCharacter::GetSingleton();  // a pointer conversion; nothing is read
    if (!player || (a_event->target.get() != player && a_event->cause.get() != player)) {
        return RE::BSEventNotifyControl::kContinue;
    }
    GameThread::Post([target = a_event->target, cause = a_event->cause] { HandleHit(target.get(), cause.get()); });
    return RE::BSEventNotifyControl::kContinue;
}

namespace
{
    // Game thread: someone died (DeathEventSink).
    void HandleDeath(RE::TESObjectREFR* dying, RE::TESObjectREFR* killer)
    {
    GameThread::Check();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !dying) return;

    const auto side = [player](RE::TESObjectREFR* a_ref) {
        using ChronicleRuntime::Side;
        auto* actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
        if (!actor) return Side::Other;
        if (actor == player) return Side::Player;
        if (actor->IsPlayerTeammate()) return Side::Ally;
        if (actor->IsCommandedActor() && actor->GetCommandingActor().get() == player) return Side::Ally;
        return Side::Other;
    };
    if (!ChronicleRuntime::ReportDeath(side(dying), side(killer))) return;

    using ChronicleRuntime::Phrase;
    auto* chronicle = Chronicle::GetSingleton();
    if (killer && killer != dying) {
        chronicle->SendMessage(
            "combat", DisplayName(killer, chronicle->Text(Phrase::Someone)),
            chronicle->Text(Phrase::Killed, DisplayName(dying, chronicle->Text(Phrase::Target))));
    } else {
        chronicle->SendMessage(
            "combat", chronicle->Text(Phrase::Combat),
            chronicle->Text(Phrase::Died, DisplayName(dying, chronicle->Text(Phrase::Someone))));
    }
    }
}

// Death events come on worker threads: the two references are held by
// NiPointer and handled on the game thread.
RE::BSEventNotifyControl DeathEventSink::ProcessEvent(
    const RE::TESDeathEvent* a_event,
    RE::BSTEventSource<RE::TESDeathEvent>*)
{
    if (!a_event || !a_event->dead || !a_event->actorDying) {
        return RE::BSEventNotifyControl::kContinue;
    }
    GameThread::Post([dying = a_event->actorDying, killer = a_event->actorKiller] { HandleDeath(dying.get(), killer.get()); });
    return RE::BSEventNotifyControl::kContinue;
}

// ANY_THREAD: only the event's level is read, and SendMessage takes any thread.
RE::BSEventNotifyControl LevelUpEventSink::ProcessEvent(
    const RE::LevelIncrease::Event* a_event,
    RE::BSTEventSource<RE::LevelIncrease::Event>*)
{
    if (a_event) {
        Chronicle::GetSingleton()->SendMessage(
            "system", "", Chronicle::GetSingleton()->Text(ChronicleRuntime::Phrase::ReachedLevel, std::to_string(a_event->newLevel)));
    }
    return RE::BSEventNotifyControl::kContinue;
}

namespace
{
    // The game's own Scaleform translator, the one the HUD movie uses, for one
    // "$" key. Nothing when the key has no entry in the Interface translation
    // files (or the translator hands the key back).
    std::optional<std::string> LookupTranslation(std::string_view a_key)
    {
        const auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !manager->loader) return std::nullopt;
        auto* translator = manager->loader->GetStateAddRef<RE::GFxTranslator>(RE::GFxState::StateType::kTranslator);
        if (!translator) return std::nullopt;
        std::string translated;
        if (const auto key = SKSE::stl::utf8_to_utf16(a_key)) {
            RE::GFxWStringBuffer result;
            RE::GFxTranslator::TranslateInfo info;
            info.key = key->c_str();
            info.result = std::addressof(result);
            translator->Translate(std::addressof(info));
            if (info.flags.all(RE::GFxTranslator::TranslateInfo::kTranslated) && !result.empty()) {
                translated = SKSE::stl::utf16_to_utf8(std::wstring_view(result)).value_or(std::string{});
            }
        }
        translator->Release();
        translated = ChronicleRuntime::StripHtml(translated);
        if (translated.empty() || translated == a_key) return std::nullopt;
        return translated;
    }
}

// Captured text with its Scaleform "$" keys translated as the HUD shows them
// (CHRON-12). The first time each key is seen, the log names it and the result.
std::string TranslateCapturedText(std::string_view a_text)
{
    if (a_text.find('$') == std::string_view::npos) return std::string(a_text);
    bool found = false;
    auto text = ChronicleRuntime::TranslateKeys(a_text, [&found](std::string_view key) {
        auto translated = LookupTranslation(key);
        found = found || translated.has_value();
        return translated;
    });
    if (text != a_text) {
        static std::mutex mutex;
        static std::unordered_set<std::string> logged;
        std::lock_guard lock(mutex);
        if (logged.size() < 256 && logged.emplace(a_text).second) {
            spdlog::info("Chronicle: translated '{}' -> '{}'{}", std::string(ChronicleUtf8::Cut(ChronicleUtf8::ReplaceInvalid(a_text).value, 160)),
                std::string(ChronicleUtf8::Cut(ChronicleUtf8::ReplaceInvalid(text).value, 160)),
                found ? "" : " (no translation; '$' dropped)");
        }
    }
    return text;
}

namespace
{
    // HUDMenu receives each HUD message (HUDData) before it is displayed. On
    // 1.6.1170 notifications never reach HUDNotifications::ProcessMessage (the
    // menu queues them itself), so capture them here from the message data.
    struct HUDMenuProcessMessage
    {
        // Returns true when the game's own display of this notification should be
        // suppressed ("notifications only in Chronicle").
        static bool Capture(const RE::UIMessage& a_message)
        {
            if (a_message.type.get() != RE::UI_MESSAGE_TYPE::kUpdate || !a_message.data) return false;
            // Identify HUDData exactly by its vtable before reading any of its fields.
            static const auto hudDataVtable = REL::Relocation<std::uintptr_t>{ RE::VTABLE_HUDData[0] }.address();
            if (*reinterpret_cast<const std::uintptr_t*>(a_message.data) != hudDataVtable) return false;

            const auto* hud = static_cast<const RE::HUDData*>(a_message.data);
            const auto type = static_cast<std::uint32_t>(hud->type.get());
            // HUD menu thread: the translator is the HUD's own.
            const std::string text = ChronicleRuntime::StripHtml(TranslateCapturedText(ChronicleRuntime::StripHtml(hud->text.c_str())));
            if (!ChronicleRuntime::IsNotificationType(type) || text.empty()) return false;

            auto* chronicle = Chronicle::GetSingleton();
            chronicle->SendMessage(ChronicleRuntime::NotificationChannel(type), "",
                ChronicleRuntime::NotificationText(chronicle->Language(), type, text));
            // Only plain notifications (type 1); quest and skill banners stay on screen.
            return type == 1 && chronicle->ShouldHideGameNotification();
        }

        static RE::UI_MESSAGE_RESULTS Thunk(RE::HUDMenu* a_this, RE::UIMessage& a_message)
        {
            bool suppress = false;
            try {
                suppress = Capture(a_message);
            } catch (...) {
                // Never let capture failures escape into the game's UI code.
            }
            // The UI system still releases the message; the HUD just never shows it.
            if (suppress) return RE::UI_MESSAGE_RESULTS::kHandled;
            return Original(a_this, a_message);
        }

        static inline REL::Relocation<decltype(Thunk)> Original;
    };
}

void NotificationHook::Install()
{
    REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_HUDMenu[0] };
    HUDMenuProcessMessage::Original = vtable.write_vfunc(0x4, HUDMenuProcessMessage::Thunk);
    spdlog::info("Chronicle: HUD notification hook installed");
}

void SubtitlePoller::Start()
{
    if (m_running.exchange(true)) {
        spdlog::info("Chronicle: SubtitlePoller::Start called but already running");
        return;
    }

    if (m_worker.joinable()) {
        m_worker.request_stop();
        m_worker.join();
    }
    const auto generation = ++m_generation;
    m_pending = false;
    m_activeSubtitles.clear();
    m_managerSubtitleActive = false;
    m_lastText.clear();
    m_lastTopicInfo = nullptr;
    ResetHudRead();
    spdlog::info("Chronicle: subtitle polling started");

    // Spawn a background thread that sleeps kPollInterval then posts one
    // game-thread task (GameThread::Post) to read SubtitleManager. m_pending keeps at
    // most one queued; the task never re-posts itself, which would drain
    // SKSE's while(!empty) queue forever and freeze the game.
    m_worker = std::jthread([this, generation](std::stop_token stop) {
        while (!stop.stop_requested() && m_running && generation == m_generation) {
            std::this_thread::sleep_for(kPollInterval);
            if (stop.stop_requested() || !m_running || generation != m_generation) break;

            if (!m_pending.exchange(true)) {
                const bool posted = GameThread::Post([this, generation]() {
                    if (generation != m_generation) return;
                    m_pending = false;
                    if (!m_running) return;
                    try {
                        Chronicle::GetSingleton()->Tick();
                        PollOnce();
                    } catch (const std::exception& e) {
                        spdlog::error("Chronicle: subtitle poll rejected: {}", e.what());
                    } catch (...) {
                        spdlog::error("Chronicle: subtitle poll rejected");
                    }
                });
                if (!posted) m_pending = false;
            }
        }
        spdlog::info("Chronicle: subtitle polling thread exiting");
    });
}

void SubtitlePoller::Stop()
{
    m_running = false;
    ++m_generation;
    if (m_worker.joinable()) {
        m_worker.request_stop();
        m_worker.join();
    }
    m_pending = false;
    m_activeSubtitles.clear();
    m_managerSubtitleActive = false;
    m_lastText.clear();
    m_lastTopicInfo = nullptr;
    ResetHudRead();
    spdlog::info("Chronicle: subtitle polling stopped");
}

void SubtitlePoller::PollOnce()
{
    // Runs on the game thread (GameThread::Post). It never posts itself again;
    // the HUD read it may post is one at a time (m_hudPending).
    if (!m_running) {
        return;
    }

    // --- Player dialogue choices ---
    // The player's lines are silent menu choices, never subtitles. When the NPC
    // starts answering, log the option the player picked first.
    {
        auto* ui = RE::UI::GetSingleton();
        auto* topics = ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) ? RE::MenuTopicManager::GetSingleton() : nullptr;
        auto* info = topics ? topics->currentTopicInfo : nullptr;
        if (info != m_lastTopicInfo) {
            m_lastTopicInfo = info;
            const auto* chosen = info ? topics->lastSelectedDialogue : nullptr;
            if (chosen && ChronicleRuntime::AnswersChoice(info, info->parentTopic, chosen->parentTopicInfo, chosen->parentTopic)) {
                const auto text = ChronicleRuntime::StripHtml(chosen->topicText.c_str());
                if (ChronicleRuntime::LooksLikeEditorId(text)) {
                    // An option with no prompt text shows its editor ID; that is not dialogue.
                    spdlog::info("Chronicle: dialogue choice '{}' looks like an editor ID; not logged", text.substr(0, 64));
                } else if (!text.empty()) {
                    ChronicleHistory::Attribution attribution;
                    attribution.speakerFormId = 0x14;  // the player
                    if (chosen->parentTopic) attribution.ownerQuest = FormKey(chosen->parentTopic->ownerQuest);
                    Chronicle::GetSingleton()->SendMessage("dialogue", PlayerDisplayName(), text, std::move(attribution));
                }
            }
        }
    }

    // --- Path 1: SubtitleManager ---
    // Populated during formal NPC→player dialogue (DialogueMenu open).
    // In AE 1.6.1170 ambient/idle follower lines do NOT go through this path.
    {
        auto* mgr = RE::SubtitleManager::GetSingleton();
        std::unordered_set<std::string> current;
        bool managerSubtitleActive = false;
        const auto dialogueRadius = Chronicle::GetSingleton()->DialogueRadius();
        // The game changes the list under the manager's own lock: copy it under
        // that lock, briefly, and work on the copy (CHRON-36).
        std::vector<std::pair<RE::ObjectRefHandle, std::string>> subtitles;
        if (mgr) {
            RE::BSSpinLockGuard locker(mgr->lock);
            subtitles.reserve(mgr->subtitles.size());
            for (const auto& info : mgr->subtitles) {
                const char* line = info.subtitle.c_str();
                subtitles.emplace_back(info.speaker, line ? line : "");
            }
        }
        for (const auto& [speaker, text] : subtitles) {
            if (!text.empty()) {
                managerSubtitleActive = true;
                std::string speakerName;
                auto speakerRef = speaker.get();
                if (speakerRef) {
                    if (auto* name = speakerRef->GetDisplayFullName()) {
                        speakerName = name;
                    }
                }

                const auto key = speakerName + '\0' + text;
                const auto distance = DistanceToPlayer(speakerRef.get());
                const bool withinRadius = IsWithinDialogueRadius(distance, dialogueRadius);
                if (withinRadius) {
                    current.insert(key);
                }
                if (withinRadius && !m_activeSubtitles.contains(key)) {
                    Chronicle::GetSingleton()->SendMessage("dialogue", speakerName, text, Attribute(speakerRef.get(), distance));
                }
                m_lastText = text;
            }
        }
        m_activeSubtitles = std::move(current);
        m_managerSubtitleActive = managerSubtitleActive;
    }

    // --- Path 2: HUD Menu GFx movie ---
    // The HUD displays subtitles for ALL speech (ambient, idle, scene dialogue)
    // by writing directly into the Scaleform movie — bypassing SubtitleManager.
    // We read the live text field value to capture what the player sees.
    // Notifications are captured by NotificationHook, not polled here.
    // Prefer the attributed manager entries while they are active.
    if (m_managerSubtitleActive) {
        m_lastHudPath = "SubtitleManager";
        ResetHudRead();
        return;
    }
    if (!m_hudCapture) {
        m_lastHudPath = "disabled (hud_subtitle_capture)";
        ResetHudRead();
        return;
    }
    HandleHudRead();
    RequestHudRead();
}

SubtitlePoller::HudRead SubtitlePoller::ReadHudSubtitle(const std::vector<std::string>& a_paths)
{
    HudRead result;
    auto* ui = RE::UI::GetSingleton();
    if (!ui) {
        return result;
    }
    result.status = HudRead::Status::kNoMovie;
    auto hudMenuPtr = ui->GetMenu("HUD Menu");
    if (!hudMenuPtr || !hudMenuPtr->uiMovie) {
        return result;
    }

    // Try known ActionScript paths for the subtitle TextField.
    // Vanilla HUD uses the first; some replacer mods use alternate names.
    result.status = HudRead::Status::kNotFound;
    auto* movie = hudMenuPtr->uiMovie.get();
    for (const auto& path : a_paths) {
        RE::GFxValue gfxVal;
        if (!movie->GetVariable(&gfxVal, path.c_str()) || !gfxVal.IsString()) {
            continue;
        }
        result.status = HudRead::Status::kFound;
        result.path = path;
        if (const char* raw = gfxVal.GetString()) {
            result.text = raw;
        }
        break;
    }
    return result;
}

void SubtitlePoller::RequestHudRead()
{
    if (m_hudPending.exchange(true)) {
        return;
    }

    std::vector<std::string> paths(kDefaultHudSubtitlePaths.begin(), kDefaultHudSubtitlePaths.end());
    paths.insert(paths.end(), m_extraHudPaths.begin(), m_extraHudPaths.end());
    // Posted from the poll task: one HUD read at a time (m_hudPending).
    const bool posted = GameThread::Post([this, epoch = m_hudEpoch.load(), paths = std::move(paths)]() {
        try {
            auto result = ReadHudSubtitle(paths);
            std::scoped_lock lock(m_hudMutex);
            // A reset since this read was queued (poller restart, or the
            // SubtitleManager took over) makes the text stale: drop it.
            if (epoch == m_hudEpoch) {
                m_hudRead = std::move(result);
            }
        } catch (...) {
            spdlog::error("Chronicle: HUD subtitle read rejected");
        }
        m_hudPending = false;
    });
    if (!posted) m_hudPending = false;
}

void SubtitlePoller::ResetHudRead()
{
    std::scoped_lock lock(m_hudMutex);
    ++m_hudEpoch;
    m_hudRead.reset();
}

void SubtitlePoller::HandleHudRead()
{
    std::optional<HudRead> read;
    {
        std::scoped_lock lock(m_hudMutex);
        read.swap(m_hudRead);
    }
    if (!read) {
        return;
    }

    switch (read->status) {
    case HudRead::Status::kNoUi:
        m_lastHudPath = "HUD Menu unavailable";
        return;
    case HudRead::Status::kNoMovie:
        m_lastHudPath = "none resolved";
        return;
    case HudRead::Status::kNotFound:
        {
            m_lastHudPath = "none resolved";
            static bool s_warned = false;
            if (!s_warned) {
                s_warned = true;
                spdlog::warn("Chronicle: HUD subtitle GFx paths not found — "
                             "subtitle capture may be incomplete");
            }
            return;
        }
    case HudRead::Status::kFound:
        break;
    }

    m_lastHudPath = read->path;
    if (read->text.empty()) {
        // No subtitle on screen; clear m_lastText so a repeated line is logged again.
        m_lastText.clear();
        return;
    }

    std::string text = read->path.ends_with(".htmlText") ? ChronicleRuntime::StripHtml(read->text) : std::move(read->text);
    if (text.empty() || text == m_lastText) {
        return;
    }

    m_lastText = text;
    spdlog::debug("Chronicle: subtitle (hud): '{}'", text);
    // No speaker name available from this path
    Chronicle::GetSingleton()->SendMessage("dialogue", "", text);
}
