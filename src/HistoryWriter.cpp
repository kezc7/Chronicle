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
#include "HistoryWriter.h"

#include <condition_variable>
#include <fstream>
#include <map>
#include <set>

namespace
{
    const std::filesystem::path kHistoryDir = L"Data/SKSE/Plugins/Chronicle/history";
    // The reader's limit, which the writer keeps to (CHRON-50).
    constexpr std::uintmax_t kMaxFileSize = ChronicleHistory::kMaxFileBytes;

    // nullopt = remove the file.
    using Job = std::optional<std::vector<ChronicleHistory::Line>>;

    std::mutex g_mutex;
    std::condition_variable g_wake;
    std::map<std::filesystem::path, Job> g_jobs;
    bool g_started = false;
    // Taken by the writer and not finished (g_mutex). Kept whole until the write
    // ends: a read meanwhile gets these lines, not the file being replaced (CHRON-35).
    std::map<std::filesystem::path, std::shared_ptr<const Job>> g_inFlight;

    void Write(const std::filesystem::path& path, const std::vector<ChronicleHistory::Line>& lines)
    {
        // Never more than the reader takes: the oldest lines give way (CHRON-50).
        std::size_t kept = 0;
        const auto text = ChronicleHistory::SerializeWithin(lines, ChronicleHistory::kMaxFileBytes, &kept);
        if (kept < lines.size()) {
            spdlog::info("Chronicle: history file '{}' keeps the newest {} of {} line(s) to stay within {} bytes",
                path.string(), kept, lines.size(), ChronicleHistory::kMaxFileBytes);
        }
        std::filesystem::create_directories(path.parent_path());
        auto temp = path;
        temp += L".tmp";
        {
            std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
            stream.exceptions(std::ios::failbit | std::ios::badbit);
            stream.write(text.data(), static_cast<std::streamsize>(text.size()));
            stream.flush();
        }
        if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error("cannot replace the file (Windows error " + std::to_string(GetLastError()) + ")");
        }
    }

    void Run()
    {
        for (;;) {
            std::vector<std::pair<std::filesystem::path, std::shared_ptr<const Job>>> jobs;
            {
                std::unique_lock lock(g_mutex);
                g_wake.wait(lock, [] { return !g_jobs.empty(); });
                for (auto& [path, job] : g_jobs) {
                    auto taken = std::make_shared<const Job>(std::move(job));
                    g_inFlight[path] = taken;
                    jobs.emplace_back(path, std::move(taken));
                }
                g_jobs.clear();
            }
            for (const auto& [path, job] : jobs) {
                try {
                    if (*job) Write(path, **job);
                    else std::filesystem::remove(path);
                } catch (const std::exception& e) {
                    spdlog::warn("Chronicle: history file '{}' not {}: {}", path.string(), *job ? "saved" : "removed", e.what());
                }
                std::lock_guard lock(g_mutex);
                // A newer job for the same file may have been taken since: only this one goes.
                if (const auto it = g_inFlight.find(path); it != g_inFlight.end() && it->second == job) g_inFlight.erase(it);
            }
        }
    }

    void Queue(std::filesystem::path path, Job job)
    {
        {
            std::lock_guard lock(g_mutex);
            g_jobs[std::move(path)] = std::move(job);
            if (!g_started) {
                g_started = true;
                std::thread(Run).detach();
            }
        }
        g_wake.notify_one();
    }
}

namespace HistoryWriter
{
    std::filesystem::path PathFor(std::uint64_t profile)
    {
        return kHistoryDir / (std::to_string(profile) + ".json");
    }

    std::filesystem::path SelfTestPath()
    {
        return kHistoryDir / L"selftest.json";
    }

    bool Pending(const std::filesystem::path& path)
    {
        std::lock_guard lock(g_mutex);
        return g_jobs.contains(path) || g_inFlight.contains(path);
    }

    void Save(std::filesystem::path path, std::vector<ChronicleHistory::Line> lines)
    {
        Queue(std::move(path), std::move(lines));
    }

    void Remove(std::filesystem::path path)
    {
        Queue(std::move(path), std::nullopt);
    }

    std::vector<ChronicleHistory::Line> Load(const std::filesystem::path& path)
    {
        try {
            // A save still queued for this file, or one being written, is newer than the disk.
            {
                std::lock_guard lock(g_mutex);
                if (const auto it = g_jobs.find(path); it != g_jobs.end()) {
                    return it->second ? *it->second : std::vector<ChronicleHistory::Line>{};
                }
                if (const auto it = g_inFlight.find(path); it != g_inFlight.end()) {
                    return *it->second ? **it->second : std::vector<ChronicleHistory::Line>{};
                }
            }
            if (!std::filesystem::exists(path)) return {};
            if (std::filesystem::file_size(path) > kMaxFileSize) {
                // An older version could write one this big. It is kept beside as .bak,
                // so the next save doesn't write over the only copy (CHRON-50).
                auto backup = path;
                backup += L".bak";
                if (MoveFileExW(path.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                    spdlog::warn("Chronicle: history file '{}' is over 4 MB and wasn't read; kept as '{}'", path.string(), backup.string());
                    return {};
                }
                throw std::runtime_error("the file exceeds 4 MB and couldn't be set aside (Windows error " + std::to_string(GetLastError()) + ")");
            }
            std::ifstream input(path, std::ios::binary);
            const auto json = nlohmann::json::parse(input, nullptr, false);
            if (json.is_discarded()) throw std::runtime_error("not valid JSON");
            return ChronicleHistory::LinesFromJson(json);
        } catch (const std::exception& e) {
            spdlog::warn("Chronicle: history file '{}' not read: {}", path.string(), e.what());
            return {};
        }
    }
}
