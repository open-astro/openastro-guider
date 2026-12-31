// The extracted frame rejection against the frozen copy of the code it came from (#142).
// legacy/multistar_legacy.cpp is a verbatim copy of MassChecker and DistanceChecker from
// guider_multistar.cpp at 7755af25 (legacy/check_twin.sh diffs it), compiled against mechanical
// stand-ins. Each test drives the twin and the production code (frame_reject.cpp) with the same
// seeded calls and requires the same results, the same state and the same Debug lines after every
// call, doubles bit for bit. Coverage counters check every path is reached. The intended difference
// is #261 (DistanceChecker back from recovering clears the forced tolerance): the sequence must
// match up to it. The refine step is not compared any more: #343 replaced it, and
// test_multistar_refine.cpp checks it against a known true field offset.

#include <gtest/gtest.h>

#include "frame_reject.h"
#include "legacy/multistar_legacy.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace
{
bool Same(double a, double b)
{
    return std::memcmp(&a, &b, sizeof a) == 0;
}
} // namespace


// --- MassChecker ---

TEST(MultistarParity, MassChecker)
{
    int checks = 0, rejects = 0, resets = 0;
    for (uint64_t seed = 1; seed <= 300; seed++)
    {
        std::mt19937_64 rng(seed);
        std::uniform_real_distribution<double> u(0., 1.);
        legacy_api::MassChecker twin;
        frame_reject::MassChecker prod;
        int64_t t = 1000 + static_cast<int64_t>(u(rng) * 1e6);
        legacy::monotonic_timers::nowMs = t;
        double base = 200 + u(rng) * 5000;
        const int exposures[] = { 500, 1000, 2000, 3000 };
        const double thresholds[] = { 0., 0.1, 0.3, 0.5, 1.0 };
        int exposure = 1000;
        bool autoExp = u(rng) < 0.5;
        for (int i = 0; i < 400; i++)
        {
            double r = u(rng);
            if (r < 0.02)
            {
                exposure = exposures[static_cast<int>(u(rng) * 4)];
                if (u(rng) < 0.3)
                    autoExp = !autoExp;
                twin.SetExposure(exposure, autoExp);
                prod.SetExposure(exposure, autoExp);
            }
            else if (r < 0.025)
            {
                twin.Reset();
                prod.Reset();
                ++resets;
            }
            else if (r < 0.03)
            {
                unsigned int w = 2000 + static_cast<unsigned int>(u(rng) * 40000);
                twin.SetTimeWindow(w);
                prod.SetTimeWindow(w);
            }
            // the sky: a drifting base, clouds, spikes and noise
            base *= 1 + (u(rng) - 0.5) * 0.02;
            double mass = base * (1 + (u(rng) - 0.5) * 0.2);
            double kind = u(rng);
            if (kind < 0.05)
                mass *= 0.3;
            else if (kind < 0.08)
                mass *= 3;
            if (autoExp)
                mass *= exposure / 1000.;
            double threshold = thresholds[static_cast<int>(u(rng) * 5)];
            double lt[4] = { -1, -1, -1, -1 }, lp[4] = { -1, -1, -1, -1 };
            bool rt = twin.CheckMass(mass, threshold, lt);
            bool rp = prod.CheckMass(mass, threshold, lp);
            ASSERT_EQ(rt, rp) << "seed " << seed << " call " << i;
            for (int k = 0; k < 4; k++)
                ASSERT_TRUE(Same(lt[k], lp[k])) << "seed " << seed << " call " << i << " limit " << k;
            ++checks;
            rejects += rp;
            t += static_cast<int64_t>(u(rng) < 0.02 ? u(rng) * 120000 : u(rng) * 5000);
            legacy::monotonic_timers::nowMs = t;
            twin.AppendData(mass);
            prod.AppendData(mass, t);
        }
    }
    EXPECT_GT(rejects, checks / 50);
    EXPECT_LT(rejects, checks / 2);
    EXPECT_GT(resets, 0);
}

// --- DistanceChecker ---

TEST(MultistarParity, DistanceChecker)
{
    std::map<int, int> states;
    int activations = 0, keptTolerance = 0;
    for (uint64_t seed = 1; seed <= 300; seed++)
    {
        std::mt19937_64 rng(seed);
        std::uniform_real_distribution<double> u(0., 1.);
        legacy::Debug.lines.clear();
        legacy_api::DistanceChecker twin;
        std::vector<std::string> log;
        frame_reject::DistanceChecker prod([&log](const std::string& s) { log.push_back(s); });
        int64_t t = static_cast<int64_t>(u(rng) * 1e7);
        legacy::Guider& g = *legacy::pFrame->pGuider;
        const double tolerances[] = { 9e99, 2., 4., 8. };
        for (int i = 0; i < 400; i++)
        {
            t += static_cast<int64_t>(u(rng) * 3000);
            legacy::monotonic_timers::nowMs = t;
            if (u(rng) < 0.04)
            {
                twin.Activate();
                prod.Activate(t);
                ++activations;
            }
            g.guiding = u(rng) < 0.95;
            g.paused = u(rng) < 0.03;
            legacy::PhdController::settling = u(rng) < 0.03;
            g.frameCount = u(rng) < 0.05 ? static_cast<unsigned int>(u(rng) * 10) : 20;
            g.avgDist = 0.2 + u(rng);
            g.avgDistRA = 0.2 + u(rng) * 0.7;
            bool raOnly = u(rng) < 0.2;
            double tolerance = tolerances[static_cast<int>(u(rng) * 4)];
            double distance = u(rng) < 0.2 ? u(rng) * 10 : u(rng) * 1.5;

            frame_reject::GuiderStatus st;
            st.guiding = g.guiding;
            st.paused = g.paused;
            st.settling = legacy::PhdController::settling;
            st.frameCount = g.frameCount;
            st.avgDist = g.CurrentErrorSmoothed(raOnly);
            bool rt = twin.CheckDistance(distance, raOnly, tolerance);
            bool rp = prod.CheckDistance(distance, tolerance, st, t);
            ASSERT_EQ(rt, rp) << "seed " << seed << " call " << i;
            ASSERT_EQ(twin.State(), static_cast<int>(prod.GetState())) << "seed " << seed << " call " << i;
            if (twin.State() == frame_reject::DistanceChecker::ST_GUIDING && twin.ForceTolerance() != 0.)
            {
                // The intended difference (#261): the twin came back from recovering with the forced
                // tolerance still set; production cleared it. They match up to here.
                ASSERT_EQ(prod.ForceTolerance(), 0.) << "seed " << seed << " call " << i;
                ++keptTolerance;
                break;
            }
            ASSERT_TRUE(Same(twin.ForceTolerance(), prod.ForceTolerance())) << "seed " << seed << " call " << i;
            ++states[twin.State()];
        }
        ASSERT_EQ(legacy::Debug.lines, log) << "seed " << seed;
    }
    EXPECT_GT(activations, 0);
    EXPECT_GT(states[frame_reject::DistanceChecker::ST_GUIDING], 0);
    EXPECT_GT(states[frame_reject::DistanceChecker::ST_WAITING], 0);
    EXPECT_GT(states[frame_reject::DistanceChecker::ST_RECOVERING], 0);
    EXPECT_GT(keptTolerance, 0); // the #261 path is reached
}
