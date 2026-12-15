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
// CHRON-55, CHRON-60: the declaration SKSE reads, written out by hand (vcpkg's
// add_commonlibsse_plugin wrote one claiming Address Library independence, so
// SKSE 2.3.1 skipped its version list and Load's own gate refused 1.7.104).
//
// AE's SKSE reads SKSEPlugin_Version and loads Chronicle only on the two AE
// versions listed: nothing claims independence, so it checks this list alone.
// SE's and VR's SKSE ask SKSEPlugin_Query (the macro's, which answers yes);
// SKSEPluginLoad's RunsOnThisGame then keeps Chronicle to SE 1.5.97 and VR 1.4.15.

#include "PCH.h"

SKSEPluginInfo(
    .Version = REL::Version{ CHRONICLE_VERSION_MAJOR, CHRONICLE_VERSION_MINOR, CHRONICLE_VERSION_PATCH, 0 },
    .Name = "Chronicle"sv,
    .Author = ""sv,
    .SupportEmail = ""sv,
    .StructCompatibility = SKSE::StructCompatibility::Dependent,
    .RuntimeCompatibility = { REL::Version{ 1, 6, 1170, 0 }, REL::Version{ 1, 7, 104, 0 } },
    .MinimumSKSEVersion = REL::Version{ 0, 0, 0, 0 }
)
