/*
 *  log_limits.h
 *  PHD Guiding
 *
 *  When the debug log starts a new file, and which old log files go when the
 *  log folder is over its size cap (#326). Kept free of wx so it can be unit
 *  tested (tests/logging/test_log_limits.cpp).
 */

#ifndef LOG_LIMITS_H_INCLUDED
#define LOG_LIMITS_H_INCLUDED

#include <cstdint>
#include <string>
#include <vector>

namespace LogLimits
{
// One debug log file is closed and a new one started past this size.
constexpr std::uint64_t kMaxFileBytes = 50ull * 1024 * 1024;
// The debug and guide logs in the log folder together are kept under this size.
constexpr std::uint64_t kMaxFolderBytes = 500ull * 1024 * 1024;
// A wall clock that moves this much further than the steady clock between two writes was set (by NTP on a
// board with no real-time clock): the file named from the old clock is closed and a new one started.
constexpr std::int64_t kClockJumpMs = 10 * 60 * 1000;

// Whether a log file that holds bytesInFile bytes is full.
bool FileIsFull(std::uint64_t bytesInFile, std::uint64_t maxBytes = kMaxFileBytes);

// Whether the wall clock jumped forward: it moved more than thresholdMs further than the steady clock over the
// same interval. A step back, or a small correction, is not a jump.
bool ClockJumpedForward(std::int64_t wallElapsedMs, std::int64_t steadyElapsedMs, std::int64_t thresholdMs = kClockJumpMs);

struct LogFile
{
    std::string path;
    std::uint64_t bytes;
    std::int64_t modified; // seconds since the epoch
};

// The files to delete, oldest first, so the files left hold no more than maxTotalBytes. A file named in keep
// (open now) is counted but never deleted, so the result can leave the total over the cap.
std::vector<std::string> FilesOverCap(std::vector<LogFile> files, std::uint64_t maxTotalBytes,
                                      const std::vector<std::string>& keep);
} // namespace LogLimits

#endif
