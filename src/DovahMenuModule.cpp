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

#include "PCH.h"
#include "DovahMenuModule.h"
#include "Chronicle.h"
#include "UiHost.h"
#include "DovahMenu_API.h"

namespace
{
    const DOVAHMENU_API::DovahMenuApi1* g_menu = nullptr;
    DOVAHMENU_API::EntryId g_entry = 0;
    // Which DLL answered: DovahMenu.dll, or DovahHub.dll with the menu built in (CHRON-59).
    const char* g_host = "";
    bool g_waitLogged = false;
    bool g_gaveUp = false;
    // What Chronicle wants the entry to show (game thread). Kept while no menu has
    // answered, so an entry registered late starts out right; also for the self-test.
    std::string g_hotkey = "Shift+0";
    std::string g_description;
    bool g_enabled = false;

    // Game thread; DovahMenu has closed and released UI mode.
    void OnOpen(void*)
    {
        Chronicle::GetSingleton()->OpenFromLauncher();
    }

    // The header's loader asks DovahMenu.dll first, then DovahHub.dll; this asks the
    // same two in the same order to name the one that answered.
    const char* AnsweringHost()
    {
        using RequestFn = const void* (*)(std::uint32_t);
        constexpr struct { const wchar_t* file; const char* name; } kHosts[] = {
            { L"DovahMenu.dll", "DovahMenu.dll" },
            { L"DovahHub.dll", "DovahHub (its built-in menu)" },
        };
        for (const auto& host : kHosts) {
            const HMODULE mod = GetModuleHandleW(host.file);
            const auto request = mod ? reinterpret_cast<RequestFn>(GetProcAddress(mod, "DovahMenu_RequestApi")) : nullptr;
            if (request && request(DOVAHMENU_API::kApiVersion1)) return host.name;
        }
        return "an unknown DLL";
    }
}

namespace DovahMenuModule
{
    void Register(bool a_lastTry)
    {
        // Once a menu has answered, Chronicle doesn't ask again: a refused entry
        // (a duplicate id, say) would only be refused again.
        if (g_menu || g_gaveUp) return;
        g_menu = DOVAHMENU_API::RequestApi();
        if (!g_menu || !g_menu->Register) {
            g_menu = nullptr;
            if (a_lastTry) {
                g_gaveUp = true;
                spdlog::info("Chronicle: DovahMenu not found (neither DovahMenu.dll nor DovahHub's built-in menu answered); no launcher entry");
            } else if (!g_waitLogged) {
                g_waitLogged = true;
                spdlog::info("Chronicle: DovahMenu hasn't answered yet; Chronicle asks again when the game's data is loaded and at the first load");
            }
            return;
        }
        g_host = AnsweringHost();
        const bool magelight = std::string_view(UiHost().Name()) == "Magelight";
        DOVAHMENU_API::EntryDesc desc{};
        desc.size = sizeof(desc);
        desc.id = "Chronicle";  // the PrismaUI view folder and the Magelight modId
        desc.name = "Chronicle";
        const auto description = Chronicle::GetSingleton()->Text(ChronicleRuntime::Phrase::MenuDescription);
        if (g_description.empty()) g_description = description;
        desc.description = g_description.c_str();
        desc.version = CHRONICLE_VERSION;
        desc.hotkey = g_hotkey.c_str();  // the entry opens settings; ApplyNativeSettings sends the saved key
        desc.framework = magelight ? DOVAHMENU_API::Framework::Magelight : DOVAHMENU_API::Framework::PrismaUI;
        desc.onOpen = &OnOpen;
        const auto result = g_menu->Register(&desc, &g_entry);
        if (result != DOVAHMENU_API::Result::Ok) g_entry = 0;
        spdlog::info("Chronicle: DovahMenu {} answered from {}; launcher entry {} (result {})",
            g_menu->hostVersion ? g_menu->hostVersion : "?", g_host, g_entry ? "registered" : "NOT registered",
            static_cast<int>(result));
        SetEnabled(g_enabled);  // greyed until a game is loaded, or as the game already is
    }

    void SetEnabled(bool a_enabled)
    {
        g_enabled = a_enabled;
        if (g_menu && g_entry && g_menu->SetEnabled) g_menu->SetEnabled(g_entry, a_enabled);
    }

    void SetDescription(std::string_view a_description)
    {
        g_description = std::string(a_description);
        if (!g_menu || !g_entry || !g_menu->SetText) return;
        g_menu->SetText(g_entry, nullptr, g_description.c_str(), nullptr);
    }

    void SetHotkey(std::string_view a_hotkey)
    {
        g_hotkey = std::string(a_hotkey.empty() ? std::string_view("Shift+0") : a_hotkey);
        if (!g_menu || !g_entry || !g_menu->SetHotkey) return;
        g_menu->SetHotkey(g_entry, g_hotkey.c_str());
    }

    ChronicleSelfTest::Entry CheckEntry(std::string_view a_expected, bool a_gameLoaded)
    {
        using ChronicleSelfTest::Result;
        constexpr const char* step = "dovahmenu.entry";
        if (!g_menu) return { step, Result::Skip, "DovahMenu is not installed, or DovahHub's built-in menu is off" };
        // DovahHub decides at kDataLoaded whether its list runs (only on Magelight UI);
        // once it is off, its API answers nullptr and nobody shows the entry.
        if (!DOVAHMENU_API::RequestApi()) return { step, Result::Skip, std::string("DovahMenu in ") + g_host + " answered at start but its list is off this session" };
        if (!g_entry) return { step, Result::Fail, "DovahMenu answered but Chronicle's entry is not registered" };
        // DovahMenu has no read-back: an entry it no longer knows answers InvalidEntry.
        const auto known = g_menu->SetText ? g_menu->SetText(g_entry, nullptr, nullptr, nullptr) : DOVAHMENU_API::Result::InvalidEntry;
        if (known != DOVAHMENU_API::Result::Ok) {
            return { step, Result::Fail, "DovahMenu doesn't know the entry (result " + std::to_string(static_cast<int>(known)) + ")" };
        }
        if (g_enabled != a_gameLoaded) {
            return { step, Result::Fail, std::string("the entry is ") + (g_enabled ? "enabled" : "greyed") + " with " +
                (a_gameLoaded ? "a game loaded" : "no game loaded") };
        }
        if (g_hotkey != a_expected) {
            return { step, Result::Fail, "the entry shows " + g_hotkey + ", the settings key gives " + std::string(a_expected) };
        }
        return { step, Result::Pass, "DovahMenu " + std::string(g_menu->hostVersion ? g_menu->hostVersion : "?") +
            " in " + g_host + " knows the entry; key " + g_hotkey + "; " + (g_enabled ? "enabled" : "greyed") };
    }
}
