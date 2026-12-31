// Which event a camera auto-reconnect made during a capture ends in (#243, #340): camera_reconnect.h, which MyFrame
// (DoTryReconnect, OnExposeComplete) and EquipmentManager drive. The daemon scenarios for it are in the faults lane of
// scripts/e2e_equipment_scenarios.py.

#include <gtest/gtest.h>

#include "camera_reconnect.h"

using CameraReconnect::Report;
using CameraReconnect::Verdict;

namespace
{
Verdict Connected()
{
    Verdict v;
    v.OnReconnecting();
    v.OnConnected();
    return v;
}
constexpr bool kCutShort = true;
constexpr bool kStaysConnected = true;
} // namespace

TEST(CameraReconnect, NothingToReportWithoutAReconnect)
{
    Verdict v;
    EXPECT_FALSE(v.AwaitingFrame());
    EXPECT_EQ(v.OnGoodFrame(), Report::None);
    EXPECT_EQ(v.OnFailedFrame(false, kStaysConnected), Report::None);
    EXPECT_EQ(v.OnFailedFrame(kCutShort, kStaysConnected), Report::None);
    EXPECT_EQ(v.OnGoodFrame(), Report::None); // the failed frames above owe nothing
}

TEST(CameraReconnect, AGoodFrameConfirmsItOnce)
{
    Verdict v = Connected();
    EXPECT_TRUE(v.AwaitingFrame());
    EXPECT_EQ(v.OnGoodFrame(), Report::Reconnected);
    EXPECT_FALSE(v.AwaitingFrame());
    EXPECT_EQ(v.OnGoodFrame(), Report::None);
}

TEST(CameraReconnect, AFailedSingleExposureOwesReconnectedToTheNextGoodFrame)
{
    // #340: this sent EquipmentReconnected on the failed frame
    Verdict v = Connected();
    EXPECT_EQ(v.OnFailedFrame(false, kStaysConnected), Report::Failed);
    EXPECT_FALSE(v.AwaitingFrame());
    EXPECT_EQ(v.OnFailedFrame(false, kStaysConnected), Report::None); // reported once
    EXPECT_EQ(v.OnFailedFrame(kCutShort, kStaysConnected), Report::None); // and a stop does not confirm it now
    EXPECT_EQ(v.OnGoodFrame(), Report::Reconnected);
    EXPECT_EQ(v.OnGoodFrame(), Report::None);
}

TEST(CameraReconnect, ACameraDisconnectedForTheRetryOwesNothing)
{
    Verdict v = Connected();
    EXPECT_EQ(v.OnFailedFrame(false, !kStaysConnected), Report::Failed);
    EXPECT_EQ(v.OnGoodFrame(), Report::None); // the #104 retry sent it when it connected the camera
}

TEST(CameraReconnect, AFrameCutShortByAStopConfirmsIt)
{
    Verdict v = Connected();
    EXPECT_EQ(v.OnFailedFrame(kCutShort, kStaysConnected), Report::Reconnected);
    EXPECT_EQ(v.OnGoodFrame(), Report::None);
}

TEST(CameraReconnect, AStopAfterADroppedFrameDoesNotConfirmIt)
{
    Verdict v = Connected();
    v.OnDroppedFrame("camera error: x");
    EXPECT_TRUE(v.AwaitingFrame()); // the next frame decides
    EXPECT_EQ(v.DroppedFailure(), "camera error: x");
    EXPECT_EQ(v.OnFailedFrame(kCutShort, kStaysConnected), Report::Failed);
    EXPECT_EQ(v.OnGoodFrame(), Report::Reconnected);

    v = Connected();
    v.OnDroppedFrame("camera error: x");
    EXPECT_EQ(v.OnGoodFrame(), Report::Reconnected); // a good frame after the dropped one confirms it
    v.OnConnected();
    EXPECT_EQ(v.OnFailedFrame(kCutShort, kStaysConnected), Report::Reconnected); // the dropped frame is forgotten
}

TEST(CameraReconnect, AFrameDroppedWithoutAReconnectIsIgnored)
{
    Verdict v;
    v.OnDroppedFrame("camera error: x");
    EXPECT_EQ(v.DroppedFailure(), "");
    v.OnConnected();
    EXPECT_EQ(v.OnFailedFrame(kCutShort, kStaysConnected), Report::Reconnected);
}

TEST(CameraReconnect, AnotherReconnectAndAnEventSentElsewhereEndIt)
{
    for (auto end : { &Verdict::OnReconnecting, &Verdict::Clear })
    {
        Verdict v = Connected();
        EXPECT_EQ(v.OnFailedFrame(false, kStaysConnected), Report::Failed);
        (v.*end)();
        EXPECT_EQ(v.OnGoodFrame(), Report::None);
    }
}
