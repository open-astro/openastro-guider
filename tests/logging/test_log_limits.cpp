// log_limits (#326).
//
// The rig's debug log reached 181 MB in one night and the log folder 407 MB on a board with 1.7 GB free; a board
// with no real-time clock named its logs from a stale clock until NTP set it. The rules live in log_limits.cpp.

#include <gtest/gtest.h>

#include "log_limits.h"

using LogLimits::ClockJumpedForward;
using LogLimits::FileIsFull;
using LogLimits::FilesOverCap;
using LogLimits::LogFile;

namespace
{
constexpr std::uint64_t MB = 1024 * 1024;
}

TEST(LogLimits, FileUnderTheCapIsNotFull)
{
    EXPECT_FALSE(FileIsFull(0));
    EXPECT_FALSE(FileIsFull(50 * MB - 1));
}

TEST(LogLimits, FileAtOrPastTheCapIsFull)
{
    EXPECT_TRUE(FileIsFull(50 * MB));
    EXPECT_TRUE(FileIsFull(181 * MB));
}

TEST(LogLimits, NtpSettingTheClockMonthsAheadIsAJump)
{
    // The rig booted at 2026-09-13 and NTP set the clock to 2026-12-12 between two writes 1 s apart
    const std::int64_t ninetyDaysMs = 90LL * 24 * 3600 * 1000;
    EXPECT_TRUE(ClockJumpedForward(ninetyDaysMs + 1000, 1000));
}

TEST(LogLimits, OrdinaryGapBetweenWritesIsNotAJump)
{
    // An hour with nothing logged: both clocks moved the same
    EXPECT_FALSE(ClockJumpedForward(3600 * 1000, 3600 * 1000));
}

TEST(LogLimits, SmallCorrectionIsNotAJump)
{
    EXPECT_FALSE(ClockJumpedForward(5000 + 30 * 1000, 5000));
    EXPECT_FALSE(ClockJumpedForward(10 * 60 * 1000, 0));
}

TEST(LogLimits, ClockSteppedBackIsNotAJump)
{
    EXPECT_FALSE(ClockJumpedForward(-90LL * 24 * 3600 * 1000, 1000));
}

TEST(LogLimits, FolderUnderTheCapLosesNothing)
{
    std::vector<LogFile> files { { "a", 100 * MB, 1 }, { "b", 400 * MB, 2 } };
    EXPECT_TRUE(FilesOverCap(files, 500 * MB, {}).empty());
}

TEST(LogLimits, FolderOverTheCapLosesItsOldestFilesFirst)
{
    std::vector<LogFile> files { { "new", 200 * MB, 30 }, { "old", 200 * MB, 10 }, { "mid", 200 * MB, 20 } };
    EXPECT_EQ(FilesOverCap(files, 500 * MB, {}), (std::vector<std::string> { "old" }));
    EXPECT_EQ(FilesOverCap(files, 300 * MB, {}), (std::vector<std::string> { "old", "mid" }));
}

TEST(LogLimits, OpenFileIsNeverDeleted)
{
    // The file being written is the oldest by date (named and touched from the stale clock) and the largest
    std::vector<LogFile> files { { "open", 450 * MB, 1 }, { "other", 100 * MB, 5 } };
    EXPECT_EQ(FilesOverCap(files, 500 * MB, { "open" }), (std::vector<std::string> { "other" }));
}

TEST(LogLimits, OpenFileAloneOverTheCapLeavesTheFolderOver)
{
    std::vector<LogFile> files { { "open", 600 * MB, 1 } };
    EXPECT_TRUE(FilesOverCap(files, 500 * MB, { "open" }).empty());
}
