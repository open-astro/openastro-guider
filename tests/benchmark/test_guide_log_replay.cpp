// Guide log replay against a real RC51 guide log (#142 Tier 4).
//
// tests/benchmark/fixtures/rc51_guidelog_2026-11-22.txt is the first 1760 lines of the RC51 guide
// log of the night of 2026-11-22 (RedCat 51, 120 mm guide scope at 6.45"/px, ASI120MM Mini,
// iOptron HAE29C, guided by this daemon driven by Ara): a calibration and five guiding sessions
// with Hysteresis on RA (hysteresis 0.10, aggression 0.90, minMove 0.08) and Resist Switch on Dec
// (aggression 75 %, minMove 0.08), 1/s exposures, dithers with their fast recenter, settling,
// pulses the mount did not take, and guiding disabled and enabled again. Its sessions have no
// parameter change the log does not record, so every guide distance and pulse it logs can be
// reproduced: the logged offsets go through the real kernels with the header's parameters and the
// logged guide distances and pulses must come back, within the log's 0.001 px rounding. That pins
// the wx-free kernels to what production computed on the rig, and the replay's reading of the log
// (where the dither reset falls, the recenter, the frame in flight at a switch).
//
// Until #323 the log did not record an algorithm or parameter set over JSON-RPC (set_algo,
// set_algo_param) while guiding, so a session with such a change could not be reproduced past it;
// other RC51 nights have them (see design/RC51_CHECKLIST.md). DetunedParametersAreCaught shows such
// a change is caught. Now the guider logs the axis's algorithm after each change
// (Mount::NotifyGuideAlgorithmChange) and the replay follows it: the tests below splice such lines
// into the fixture's last session.

#include "guide_log_replay.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#ifndef GUIDE_LOG_FIXTURE
# error GUIDE_LOG_FIXTURE must name the RC51 guide log fixture
#endif

using namespace guide_log_replay;

namespace
{

std::vector<guide_log::Session> Sessions()
{
    std::vector<guide_log::Session> sessions;
    std::string error;
    EXPECT_TRUE(guide_log::ParseFile(GUIDE_LOG_FIXTURE, &sessions, &error)) << error;
    return sessions;
}

bool SameBits(double a, double b)
{
    return std::memcmp(&a, &b, sizeof a) == 0;
}

guide_log::Event Change(bool ra, const guide_log::Algorithm& to)
{
    guide_log::Event e;
    e.kind = guide_log::Event::AlgorithmChange;
    e.raAxis = ra;
    e.algorithm = to;
    return e;
}

// The index in s.events of a frame row in the second half of the session with an RA guide distance
// well over minMove, the event after it a frame row too: Hysteresis's aggression changes its answer
size_t MidSessionRow(const guide_log::Session& s)
{
    for (size_t i = s.events.size() / 2; i + 1 < s.events.size(); i++)
    {
        const guide_log::Event& e = s.events[i];
        if (e.kind == guide_log::Event::FrameRow && !e.frame.dropped && std::fabs(e.frame.raGuide) > 0.3 &&
            s.events[i + 1].kind == guide_log::Event::FrameRow && !s.events[i + 1].frame.dropped)
            return i;
    }
    ADD_FAILURE() << "no mid-session row";
    return 0;
}

void ExpectReproduced(const SessionReport& r)
{
    for (const AxisReproduction *a : { &r.ra, &r.dec })
    {
        SCOPED_TRACE(a->algorithm);
        for (const Mismatch& m : a->mismatches)
            ADD_FAILURE() << "line " << m.line << " frame " << m.frame << " " << m.axis << ": input " << m.input << " logged "
                          << m.logged << " replayed " << m.replayed;
        EXPECT_EQ(a->distanceMatches + a->thresholdAmbiguous, a->steps);
        EXPECT_EQ(a->durationMatches, a->durationsChecked);
    }
    EXPECT_LT(r.selfReplayMaxError, 1e-6);
    EXPECT_NEAR(r.selfReplay.ra, r.logged.ra, 1e-6);
    EXPECT_NEAR(r.selfReplay.dec, r.logged.dec, 1e-6);
}

} // namespace

TEST(GuideLogReplay, ReadsTheSessionHeaders)
{
    std::vector<guide_log::Session> sessions = Sessions();
    ASSERT_EQ(sessions.size(), 5u);
    const int lines[] = { 92, 283, 627, 743, 1086 };
    const int frames[] = { 114, 295, 88, 299, 561 };
    for (size_t i = 0; i < sessions.size(); i++)
    {
        const guide_log::Session& s = sessions[i];
        SCOPED_TRACE(s.begins);
        EXPECT_EQ(s.line, lines[i]);
        EXPECT_EQ(s.FrameCount(), frames[i]);
        EXPECT_TRUE(s.mount);
        EXPECT_DOUBLE_EQ(s.pixelScale, 6.45);
        EXPECT_DOUBLE_EQ(s.exposureMs, 1000.);
        EXPECT_DOUBLE_EQ(s.xRate, 1.196);
        EXPECT_DOUBLE_EQ(s.yRate, 1.067);
        EXPECT_DOUBLE_EQ(s.xAngle, -96.7);
        EXPECT_DOUBLE_EQ(s.yAngle, -11.6);
        EXPECT_EQ(s.x.name, "Hysteresis");
        EXPECT_DOUBLE_EQ(s.x.hysteresis, 0.1);
        EXPECT_DOUBLE_EQ(s.x.aggression, 0.9);
        EXPECT_DOUBLE_EQ(s.x.minMove, 0.08);
        EXPECT_EQ(s.y.name, "Resist Switch");
        EXPECT_DOUBLE_EQ(s.y.aggression, 0.75);
        EXPECT_DOUBLE_EQ(s.y.minMove, 0.08);
        EXPECT_TRUE(s.y.fastSwitch);
        EXPECT_FALSE(s.backlashComp);
        EXPECT_EQ(s.maxRaMs, 2500);
        EXPECT_EQ(s.maxDecMs, 2500);
        EXPECT_EQ(s.decGuideMode, "Auto");
    }
    // the last session disables guiding and enables it again; the others dither
    int dithers = 0;
    int switches = 0;
    for (const guide_log::Session& s : sessions)
    {
        for (const guide_log::Event& e : s.events)
        {
            dithers += e.kind == guide_log::Event::Dither;
            switches += e.kind == guide_log::Event::GuidingEnabled || e.kind == guide_log::Event::GuidingDisabled;
        }
    }
    EXPECT_GE(dithers, 15);
    EXPECT_EQ(switches, 2);
}

TEST(GuideLogReplay, KernelsReproduceTheLoggedCorrections)
{
    int steps = 0;
    int ambiguous = 0;
    int unsent = 0;
    for (const guide_log::Session& s : Sessions())
    {
        SCOPED_TRACE(s.begins);
        SessionReport r = ReplaySession(s);
        for (const AxisReproduction *a : { &r.ra, &r.dec })
        {
            SCOPED_TRACE(a->algorithm);
            ASSERT_TRUE(a->supported);
            for (const Mismatch& m : a->mismatches)
                ADD_FAILURE() << "line " << m.line << " frame " << m.frame << " " << m.axis << ": input " << m.input
                              << " logged " << m.logged << " replayed " << m.replayed << ", pulse logged " << m.loggedMs
                              << " replayed " << m.replayedMs;
            EXPECT_EQ(a->distanceMatches + a->thresholdAmbiguous, a->steps);
            EXPECT_LE(a->maxDistanceError, 0.002);
            EXPECT_EQ(a->durationMatches, a->durationsChecked);
            EXPECT_GT(a->durationsChecked, 0);
            steps += a->steps;
            ambiguous += a->thresholdAmbiguous;
            unsent += a->unsent;
        }
    }
    // a threshold inside the log's rounding is rare; so is a pulse the mount did not take (the
    // last frame of a session, mostly)
    EXPECT_GT(steps, 2500);
    EXPECT_LE(ambiguous * 100, steps);
    EXPECT_LE(unsent, 10);
}

TEST(GuideLogReplay, SelfReplayGivesBackTheLoggedOffsets)
{
    // the logged algorithm, closed loop on the motion rebuilt from the log, puts the star where the
    // log has it, frame for frame: the reconstruction and the pulse model are the log's
    for (const guide_log::Session& s : Sessions())
    {
        SCOPED_TRACE(s.begins);
        SessionReport r = ReplaySession(s);
        EXPECT_LT(r.selfReplayMaxError, 1e-6);
        EXPECT_NEAR(r.selfReplay.ra, r.logged.ra, 1e-6);
        EXPECT_NEAR(r.selfReplay.dec, r.logged.dec, 1e-6);
        EXPECT_GT(r.logged.frames, 0);
    }
}

TEST(GuideLogReplay, ReplayIsDeterministic)
{
    std::vector<guide_log::Session> sessions = Sessions();
    for (const guide_log::Session& s : sessions)
    {
        SCOPED_TRACE(s.begins);
        SessionReport a = ReplaySession(s);
        SessionReport b = ReplaySession(s);
        EXPECT_EQ(a.ra.distanceMatches, b.ra.distanceMatches);
        EXPECT_EQ(a.dec.distanceMatches, b.dec.distanceMatches);
        EXPECT_TRUE(SameBits(a.selfReplay.ra, b.selfReplay.ra));
        EXPECT_TRUE(SameBits(a.selfReplay.dec, b.selfReplay.dec));
        EXPECT_TRUE(SameBits(a.uncorrected.ra, b.uncorrected.ra));
        ASSERT_EQ(a.raPredictions.size(), b.raPredictions.size());
        for (size_t i = 0; i < a.raPredictions.size(); i++)
            EXPECT_TRUE(SameBits(a.raPredictions[i].rms, b.raPredictions[i].rms)) << a.raPredictions[i].algorithm;
        ASSERT_EQ(a.decPredictions.size(), b.decPredictions.size());
        for (size_t i = 0; i < a.decPredictions.size(); i++)
            EXPECT_TRUE(SameBits(a.decPredictions[i].rms, b.decPredictions[i].rms)) << a.decPredictions[i].algorithm;
    }
    // and the report, byte for byte
    std::vector<SessionReport> first;
    std::vector<SessionReport> second;
    for (const guide_log::Session& s : sessions)
    {
        first.push_back(ReplaySession(s));
        second.push_back(ReplaySession(s));
    }
    EXPECT_EQ(Markdown("fixture", first), Markdown("fixture", second));
}

TEST(GuideLogReplay, DetunedParametersAreCaught)
{
    // the check is not vacuous: the RA aggression the night did not use (0.7 for 0.9), or a Dec
    // minMove of 0.15 for 0.08, leaves most of the guide distances unreproduced
    std::vector<guide_log::Session> sessions = Sessions();
    guide_log::Session s = sessions[4];
    s.x.aggression = 0.7;
    s.y.minMove = 0.15;
    SessionReport r = ReplaySession(s);
    EXPECT_LT(r.ra.distanceMatches * 2, r.ra.steps);
    EXPECT_LT(r.dec.distanceMatches + r.dec.thresholdAmbiguous, r.dec.steps * 9 / 10);
    EXPECT_FALSE(r.ra.mismatches.empty());
}

TEST(GuideLogReplay, PredictionsAreFiniteAndGuidingHelped)
{
    for (const guide_log::Session& s : Sessions())
    {
        SCOPED_TRACE(s.begins);
        SessionReport r = ReplaySession(s);
        ASSERT_EQ(r.raPredictions.size(), 5u); // as logged, then the four kernels' defaults
        ASSERT_EQ(r.decPredictions.size(), 5u);
        EXPECT_EQ(r.raPredictions[0].algorithm.find("Hysteresis"), 0u);
        EXPECT_NE(r.raPredictions[0].algorithm.find("as logged"), std::string::npos);
        // as logged, closed loop, is the self-replay
        EXPECT_NEAR(r.raPredictions[0].rms, r.logged.ra, 0.05 * r.logged.ra + 1e-9);
        EXPECT_NEAR(r.decPredictions[0].rms, r.logged.dec, 0.05 * r.logged.dec + 1e-9);
        for (const Prediction& p : r.raPredictions)
            EXPECT_TRUE(std::isfinite(p.rms) && p.rms > 0.) << p.algorithm;
        for (const Prediction& p : r.decPredictions)
            EXPECT_TRUE(std::isfinite(p.rms) && p.rms > 0.) << p.algorithm;
        // a long session: the rebuilt motion is far worse than what was guided
        if (r.logged.frames > 200)
        {
            EXPECT_GT(r.uncorrected.ra, 3. * r.logged.ra);
            EXPECT_GT(r.uncorrected.dec, 3. * r.logged.dec);
        }
    }
}

TEST(GuideLogReplay, ReadsAlgorithmChanges)
{
    // the lines Mount::NotifyGuideAlgorithmChange writes through GuidingLog::SetGuidingParam (#323)
    std::istringstream log(
        "Guiding Begins at 2026-12-06 22:00:00\n"
        "X guide algorithm = Hysteresis, Hysteresis = 0.100, Aggression = 0.900, Minimum move = 0.080\n"
        "Y guide algorithm = Resist Switch, Minimum move = 0.080 Aggression = 75% FastSwitch = enabled\n"
        "Frame,Time,mount,dx,dy,RARawDistance,DECRawDistance,RAGuideDistance,DECGuideDistance,RADuration,RADirection,"
        "DECDuration,DECDirection,XStep,YStep,StarMass,SNR,ErrorCode\n"
        "1,1.000,\"Mount\",0.100,0.200,0.100,0.200,0.090,0.150,75,W,141,S,,,1234,25.00,0\n"
        "INFO: Guiding parameter change, X guide algorithm = Hysteresis, Hysteresis = 0.100, Aggression = 0.700, "
        "Minimum move = 0.150\n"
        "INFO: Guiding parameter change, AO X guide algorithm = Hysteresis, Hysteresis = 0.300, Aggression = 0.500, "
        "Minimum move = 0.300\n"
        "INFO: Guiding parameter change, Y guide algorithm = Lowpass2, Aggressiveness = 80.000, Minimum move = 0.200\n"
        "INFO: Guiding parameter change, Y guide algorithm = Resist Switch, Minimum move = 0.120 Aggression = 60% "
        "FastSwitch = disabled\n"
        "INFO: Guiding parameter change, X guide algorithm = Predictive PEC, Control gain = 0.600, Prediction gain = "
        "0.500, Minimum move = 0.200, Hyperparameters, Length scale long range SE kernel = 700.000\n"
        "2,2.000,\"Mount\",0.100,0.200,0.100,0.200,0.090,0.150,75,W,141,S,,,1234,25.00,0\n"
        "Guiding Ends at 2026-12-06 22:00:03\n");
    std::vector<guide_log::Session> sessions;
    std::string error;
    ASSERT_TRUE(guide_log::Parse(log, &sessions, &error)) << error;
    ASSERT_EQ(sessions.size(), 1u);
    std::vector<guide_log::Event> changes;
    for (const guide_log::Event& e : sessions[0].events)
        if (e.kind == guide_log::Event::AlgorithmChange)
            changes.push_back(e);
    ASSERT_EQ(changes.size(), 4u); // the AO's is not the mount's
    EXPECT_TRUE(changes[0].raAxis);
    EXPECT_EQ(changes[0].algorithm.name, "Hysteresis");
    EXPECT_DOUBLE_EQ(changes[0].algorithm.hysteresis, 0.1);
    EXPECT_DOUBLE_EQ(changes[0].algorithm.aggression, 0.7);
    EXPECT_DOUBLE_EQ(changes[0].algorithm.minMove, 0.15);
    EXPECT_FALSE(changes[1].raAxis);
    EXPECT_EQ(changes[1].algorithm.name, "Lowpass2");
    EXPECT_DOUBLE_EQ(changes[1].algorithm.aggressiveness, 80.);
    EXPECT_DOUBLE_EQ(changes[1].algorithm.minMove, 0.2);
    EXPECT_FALSE(changes[2].raAxis);
    EXPECT_EQ(changes[2].algorithm.name, "Resist Switch");
    EXPECT_DOUBLE_EQ(changes[2].algorithm.aggression, 0.6);
    EXPECT_DOUBLE_EQ(changes[2].algorithm.minMove, 0.12);
    EXPECT_FALSE(changes[2].algorithm.fastSwitch);
    EXPECT_TRUE(changes[3].raAxis);
    EXPECT_EQ(changes[3].algorithm.name, "Predictive PEC");
    EXPECT_FALSE(MakeAlgorithm(changes[3].algorithm)); // not in the kernel set
    EXPECT_EQ(sessions[0].FrameCount(), 2);
}

TEST(GuideLogReplay, ChangeBeforeTheFirstFrameIsFollowed)
{
    // a header with the parameters the night did not use (as DetunedParametersAreCaught), then a
    // change to the ones it did before the first frame: everything is reproduced again
    guide_log::Session s = Sessions()[4];
    guide_log::Algorithm x = s.x;
    guide_log::Algorithm y = s.y;
    s.x.aggression = 0.7;
    s.y.minMove = 0.15;
    s.events.insert(s.events.begin(), { Change(true, x), Change(false, y) });
    SessionReport r = ReplaySession(s);
    ExpectReproduced(r);
    EXPECT_EQ(r.ra.algorithmChanges, 1);
    EXPECT_EQ(r.dec.algorithmChanges, 1);
    EXPECT_EQ(r.ra.beforeChange, 0);
    EXPECT_GT(r.ra.steps, 500);
    EXPECT_NE(Markdown("spliced", { r }).find("then 1 change while guiding"), std::string::npos);
    ASSERT_FALSE(r.raPredictions.empty());
    EXPECT_NE(r.raPredictions[0].algorithm.find("as logged (with its 1 change)"), std::string::npos);
    EXPECT_NEAR(r.raPredictions[0].rms, r.logged.ra, 0.05 * r.logged.ra + 1e-9);
}

TEST(GuideLogReplay, MidSessionChangeIsFollowed)
{
    // the detuned header again, set right only in the middle of the session: the frames before the
    // change are not reproduced, every frame after it is
    guide_log::Session s = Sessions()[4];
    guide_log::Algorithm x = s.x;
    s.x.aggression = 0.7;
    size_t at = MidSessionRow(s);
    int changeLine = s.events[at].line;
    s.events.insert(s.events.begin() + at, Change(true, x));
    Options opt;
    opt.maxMismatchesKept = 100000;
    SessionReport r = ReplaySession(s, opt);
    EXPECT_EQ(r.ra.algorithmChanges, 1);
    int before = 0;
    for (const Mismatch& m : r.ra.mismatches)
    {
        EXPECT_LT(m.line, changeLine) << "frame " << m.frame << " after the change";
        before += m.line < changeLine;
    }
    EXPECT_GT(before, 20);
}

TEST(GuideLogReplay, FrameInFlightAtAChangeMayGoOutBeforeIt)
{
    // set_algo_param lands while the worker computes a frame, whose row the log has after the
    // change; set back before the next frame. The frame went out with the parameters before the
    // change, which the replay accepts for that frame only, and the instance kept its state
    guide_log::Session s = Sessions()[4];
    guide_log::Algorithm x = s.x;
    guide_log::Algorithm detuned = x;
    detuned.aggression = 0.7;
    size_t at = MidSessionRow(s);
    s.events.insert(s.events.begin() + at + 1, Change(true, x));
    s.events.insert(s.events.begin() + at, Change(true, detuned));
    SessionReport r = ReplaySession(s);
    ExpectReproduced(r);
    EXPECT_EQ(r.ra.algorithmChanges, 2);
    EXPECT_EQ(r.ra.beforeChange, 1);

    // a frame the change did reach is not let through: detuned for two frames, the second is caught
    // (Hysteresis carries the wrong answer into the frame after it too)
    guide_log::Session t = Sessions()[4];
    at = MidSessionRow(t);
    ASSERT_EQ(t.events[at + 2].kind, guide_log::Event::FrameRow);
    int second = t.events[at + 1].frame.frame;
    t.events.insert(t.events.begin() + at + 2, Change(true, x));
    t.events.insert(t.events.begin() + at, Change(true, detuned));
    SessionReport r2 = ReplaySession(t);
    EXPECT_EQ(r2.ra.beforeChange, 1);
    ASSERT_FALSE(r2.ra.mismatches.empty());
    EXPECT_EQ(r2.ra.mismatches.front().frame, second);
    EXPECT_LE(r2.ra.mismatches.size(), 2u);
}

TEST(GuideLogReplay, AlgorithmTheKernelsDoNotHaveIsSkipped)
{
    // set_algo to ZFilter for the rest of the session: its frames are not checked, not mismatched,
    // and the self-replay follows the log through them
    guide_log::Session s = Sessions()[4];
    SessionReport whole = ReplaySession(s);
    guide_log::Algorithm z;
    z.name = "ZFilter";
    z.minMove = 0.1;
    size_t at = MidSessionRow(s);
    s.events.insert(s.events.begin() + at, Change(true, z));
    SessionReport r = ReplaySession(s);
    ExpectReproduced(r);
    EXPECT_TRUE(r.ra.supported);
    EXPECT_GT(r.ra.unsupportedSteps, 50);
    EXPECT_EQ(r.ra.steps + r.ra.unsupportedSteps, whole.ra.steps);
    EXPECT_EQ(r.dec.steps, whole.dec.steps);
    EXPECT_NE(Markdown("spliced", { r }).find("not replayable"), std::string::npos);
}
