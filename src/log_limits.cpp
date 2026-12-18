/*
 *  log_limits.cpp
 *  PHD Guiding
 *
 *  See log_limits.h.
 */

#include "log_limits.h"

#include <algorithm>

namespace LogLimits
{
bool FileIsFull(std::uint64_t bytesInFile, std::uint64_t maxBytes)
{
    return bytesInFile >= maxBytes;
}

bool ClockJumpedForward(std::int64_t wallElapsedMs, std::int64_t steadyElapsedMs, std::int64_t thresholdMs)
{
    return wallElapsedMs - steadyElapsedMs > thresholdMs;
}

std::vector<std::string> FilesOverCap(std::vector<LogFile> files, std::uint64_t maxTotalBytes,
                                      const std::vector<std::string>& keep)
{
    std::uint64_t total = 0;
    for (const LogFile& f : files)
        total += f.bytes;

    std::stable_sort(files.begin(), files.end(), [](const LogFile& a, const LogFile& b)
                     { return a.modified != b.modified ? a.modified < b.modified : a.path < b.path; });

    std::vector<std::string> remove;
    for (const LogFile& f : files)
    {
        if (total <= maxTotalBytes)
            break;
        if (std::find(keep.begin(), keep.end(), f.path) != keep.end())
            continue;
        remove.push_back(f.path);
        total -= f.bytes;
    }
    return remove;
}
} // namespace LogLimits
