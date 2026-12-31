// Imaging-gear poller tests (open-astro/openastro-phd2#33,
// open-astro/openastro-guider#82): what is read from which device, the
// imaging-camera choice, INFO lines from changes between polls, and that
// the cache never waits on a slow server.

#include <gtest/gtest.h>

#include "imaging_gear_poller.h"

#include <atomic>
#include <cmath>
#include <map>
#include <set>

using namespace ImagingGear;
using namespace std::chrono_literals;

namespace
{
struct FakeServer
{
    std::mutex mutex;
    bool reachable = true;
    std::vector<ConfiguredDevice> devices;
    std::map<std::string, std::string> strings;
    std::map<std::string, double> doubles;
    std::map<std::string, int> ints;
    std::map<std::string, bool> bools;
    std::map<std::string, std::vector<std::string>> stringLists;
    std::map<std::string, std::vector<int>> intLists;
    std::atomic<int> delayMs { 0 };
    std::atomic<int> calls { 0 };
    std::set<std::string> disconnected; // "filterwheel/0": every read but name and connected is NotConnected (1031)
    std::set<std::string> refused; // the paths answered NotConnected, whatever `connected` says
    std::map<std::string, int> reads; // per path
    int notConnected = 0; // reads answered NotConnected
    std::function<void()> onDiscover; // run in ConfiguredDevices, before it answers
};

class FakeReader : public Reader
{
    FakeServer& m_s;
    bool m_notConnected = false;

    // guarded by m_s.mutex
    bool Refused(const std::string& path)
    {
        const std::string device = path.substr(0, path.rfind('/')), property = path.substr(path.rfind('/') + 1);
        return m_s.refused.count(path) || (m_s.disconnected.count(device) && property != "name" && property != "connected");
    }

    template<typename M, typename T>
    bool Lookup(M& map, const std::string& path, T *value)
    {
        ++m_s.calls;
        std::this_thread::sleep_for(std::chrono::milliseconds(m_s.delayMs.load()));
        std::lock_guard<std::mutex> lock(m_s.mutex);
        ++m_s.reads[path];
        m_notConnected = m_s.reachable && Refused(path);
        if (m_notConnected)
        {
            ++m_s.notConnected;
            return false;
        }
        auto it = map.find(path);
        if (!m_s.reachable || it == map.end())
            return false;
        *value = it->second;
        return true;
    }

public:
    explicit FakeReader(FakeServer& s) : m_s(s) { }
    bool ConfiguredDevices(std::vector<ConfiguredDevice> *d) override
    {
        ++m_s.calls;
        std::this_thread::sleep_for(std::chrono::milliseconds(m_s.delayMs.load()));
        if (m_s.onDiscover)
            m_s.onDiscover();
        std::lock_guard<std::mutex> lock(m_s.mutex);
        *d = m_s.devices;
        return m_s.reachable;
    }
    bool ServerName(std::string *name) override
    {
        *name = "AlpacaBridge";
        return true;
    }
    bool GetString(const std::string& p, std::string *v) override { return Lookup(m_s.strings, p, v); }
    bool GetDouble(const std::string& p, double *v) override { return Lookup(m_s.doubles, p, v); }
    bool GetInt(const std::string& p, int *v) override { return Lookup(m_s.ints, p, v); }
    bool GetBool(const std::string& p, bool *v) override { return Lookup(m_s.bools, p, v); }
    bool GetStringList(const std::string& p, std::vector<std::string> *v) override { return Lookup(m_s.stringLists, p, v); }
    bool GetIntList(const std::string& p, std::vector<int> *v) override { return Lookup(m_s.intLists, p, v); }
    bool NotConnected() const override { return m_notConnected; }
};

// guide camera 0, imaging camera 1, telescope 0, filter wheel, focuser, conditions
void Rig(FakeServer& s)
{
    s.devices = { { "Telescope", 0, "EQ6" },   { "Camera", 0, "ASI120MM" }, { "Camera", 1, "ASI2600MM" },
                  { "FilterWheel", 0, "EFW" }, { "Focuser", 0, "EAF" },     { "ObservingConditions", 0, "WeeWX" } };
    s.strings["telescope/0/name"] = "EQ6-R Pro";
    s.doubles["telescope/0/focallength"] = 0.25;
    s.doubles["telescope/0/aperturediameter"] = 0.051;
    s.strings["camera/1/name"] = "ZWO ASI2600MM Pro";
    s.strings["camera/1/sensorname"] = "IMX571";
    s.ints["camera/1/sensortype"] = 0;
    s.doubles["camera/1/pixelsizex"] = 3.76;
    s.doubles["camera/1/pixelsizey"] = 3.76;
    s.ints["camera/1/cameraxsize"] = 6248;
    s.ints["camera/1/cameraysize"] = 4176;
    s.ints["camera/1/binx"] = 1;
    s.ints["camera/1/biny"] = 1;
    s.ints["camera/1/gain"] = 100;
    s.ints["camera/1/offset"] = 50;
    s.ints["camera/1/readoutmode"] = 1;
    s.stringLists["camera/1/readoutmodes"] = { "Normal", "High Gain" };
    s.bools["camera/1/cooleron"] = true;
    s.doubles["camera/1/ccdtemperature"] = -10.0;
    s.ints["camera/1/camerastate"] = 0;
    s.strings["filterwheel/0/name"] = "ZWO EFW";
    s.stringLists["filterwheel/0/names"] = { "L", "R", "Ha", "OIII" };
    s.intLists["filterwheel/0/focusoffsets"] = { 0, 5, 0, 12 };
    s.ints["filterwheel/0/position"] = 2;
    s.strings["focuser/0/name"] = "ZWO EAF";
    s.ints["focuser/0/position"] = 12345;
    s.doubles["focuser/0/temperature"] = 8.4;
    s.strings["observingconditions/0/name"] = "WeeWX";
    s.doubles["observingconditions/0/windspeed"] = 3.2;
    s.doubles["observingconditions/0/temperature"] = 8.9;
}

Context AlpacaContext()
{
    Context c;
    c.alpaca = true;
    c.host = "192.168.1.20";
    c.port = 11111;
    c.guideCamera = 0;
    c.telescope = 0;
    return c;
}

Poller::ReaderFactory FactoryFor(FakeServer& s)
{
    return [&s](const std::string&, long) { return std::unique_ptr<Reader>(new FakeReader(s)); };
}

Poller::Timing Instant()
{
    Poller::Timing t;
    t.fast = 0ms;
    t.full = 1h;
    t.conditions = 1h;
    t.retry = 0ms;
    return t;
}
}

TEST(ImagingGearPoller, ReadsTheRig)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();

    Snapshot snap = p.Latest();
    EXPECT_EQ(snap.source, Source::Alpaca);
    EXPECT_EQ(snap.server, "AlpacaBridge 192.168.1.20:11111");
    ASSERT_TRUE(snap.telescope);
    EXPECT_EQ(snap.telescope->name, "EQ6-R Pro");
    EXPECT_DOUBLE_EQ(*snap.telescope->focalLengthM, 0.25);
    ASSERT_TRUE(snap.camera);
    EXPECT_EQ(snap.camera->name, "ZWO ASI2600MM Pro");
    EXPECT_EQ(snap.camera->readoutMode, std::string("High Gain"));
    ASSERT_TRUE(snap.filterWheel);
    EXPECT_EQ(snap.filterWheel->position, 2);
    ASSERT_TRUE(snap.focuser);
    ASSERT_TRUE(snap.conditions);
    EXPECT_FALSE(snap.conditions->starFwhm.has_value()); // not reported
    EXPECT_FALSE(snap.rotator.has_value()); // none configured
    EXPECT_NEAR(*PixelScale(snap), 3.10, 0.005);
}

TEST(ImagingGearPoller, NotAlpacaAndUnreachable)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(Context());
    p.PollOnce();
    EXPECT_EQ(p.Latest().source, Source::NotAlpaca);
    EXPECT_EQ(s.calls, 0);

    s.reachable = false;
    p.SetContext(AlpacaContext());
    p.PollOnce();
    EXPECT_EQ(p.Latest().source, Source::Unavailable);
}

TEST(ImagingGearPoller, PicksTheConnectedExposingCamera)
{
    FakeServer s;
    Rig(s);
    s.devices.push_back({ "Camera", 2, "Spare" });
    s.bools["camera/1/connected"] = true;
    s.ints["camera/1/camerastate"] = 2;
    s.bools["camera/2/connected"] = false;
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();
    ASSERT_TRUE(p.Latest().camera);
    EXPECT_EQ(p.Latest().camera->name, "ZWO ASI2600MM Pro");
}

TEST(ImagingGearPoller, SeveralIdleConnectedCamerasAreAmbiguous)
{
    FakeServer s;
    Rig(s);
    s.devices.push_back({ "Camera", 2, "Spare" });
    s.bools["camera/1/connected"] = true;
    s.bools["camera/2/connected"] = true;
    s.ints["camera/2/camerastate"] = 0;
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();
    EXPECT_FALSE(p.Latest().camera.has_value());
    EXPECT_EQ(p.Latest().ambiguousCameras, 2);
}

TEST(ImagingGearPoller, ChangesBetweenPollsBecomeInfoLines)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();
    EXPECT_TRUE(p.TakeInfoLines().empty());

    s.ints["filterwheel/0/position"] = 3;
    s.ints["camera/1/camerastate"] = 2;
    p.PollOnce();
    std::vector<std::string> lines = p.TakeInfoLines();
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], "INFO: EQUIPMENT Filter = OIII, Position = 4 of 4, Focus offset = 12");
    EXPECT_EQ(lines[1], "INFO: IMAGING EXPOSURE start, Duration = unknown, Filter = OIII");

    s.ints["camera/1/camerastate"] = 3; // reading out
    s.doubles["camera/1/lastexposureduration"] = 300.0;
    p.PollOnce();
    lines = p.TakeInfoLines();
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0], "INFO: IMAGING EXPOSURE end, Duration = 300.0 s");
    EXPECT_TRUE(p.TakeInfoLines().empty());
}

TEST(ImagingGearPoller, ConditionsLineOncePerInterval)
{
    FakeServer s;
    Rig(s);
    Poller::Timing t = Instant();
    t.conditions = 0ms;
    Poller p(FactoryFor(s), t, false);
    p.SetContext(AlpacaContext());
    p.PollOnce();
    std::vector<std::string> lines = p.TakeInfoLines();
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0].rfind("INFO: CONDITIONS Seeing = unknown, Wind speed = 3.2 m/s", 0), 0u) << lines[0];
}

TEST(ImagingGearPoller, CacheNeverWaitsForASlowServer)
{
    FakeServer s;
    Rig(s);
    s.delayMs = 5000; // every request takes 5 s
    Poller::Timing t;
    Poller p(FactoryFor(s), t, true);
    p.SetContext(AlpacaContext());
    std::this_thread::sleep_for(50ms); // the poll thread is now inside a 5 s request

    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; i++)
    {
        p.SetContext(AlpacaContext());
        (void) p.Latest();
        (void) p.TakeInfoLines();
    }
    EXPECT_LT(std::chrono::steady_clock::now() - start, 100ms);
    s.delayMs = 0;
}

TEST(ImagingGearPoller, StoppingDoesNotFinishASlowPollCycle)
{
    FakeServer s;
    Rig(s);
    s.delayMs = 300; // a full cycle is ~40 reads: 12 s
    auto p = std::make_unique<Poller>(FactoryFor(s), Poller::Timing(), true);
    p->SetContext(AlpacaContext());
    std::this_thread::sleep_for(50ms);

    auto start = std::chrono::steady_clock::now();
    p.reset(); // waits for the read in flight only
    EXPECT_LT(std::chrono::steady_clock::now() - start, 1000ms);
}

TEST(ImagingGearPoller, AFailedReadIsNotAMove)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();

    s.ints.erase("filterwheel/0/position"); // one read times out
    s.ints.erase("focuser/0/position");
    p.PollOnce();
    EXPECT_EQ(p.Latest().filterWheel->position, 2); // last known value kept
    s.ints["filterwheel/0/position"] = 2;
    s.ints["focuser/0/position"] = 12345;
    p.PollOnce();
    EXPECT_TRUE(p.TakeInfoLines().empty());
}

TEST(ImagingGearPoller, AWheelThatMovesBackToTheSameFilterIsNotAChange)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();

    s.ints["filterwheel/0/position"] = -1; // moving
    p.PollOnce();
    EXPECT_FALSE(p.Latest().filterWheel->position.has_value());
    s.ints["filterwheel/0/position"] = 2;
    p.PollOnce();
    EXPECT_TRUE(p.TakeInfoLines().empty());

    s.ints["filterwheel/0/position"] = -1;
    p.PollOnce();
    s.ints["filterwheel/0/position"] = 3;
    p.PollOnce();
    std::vector<std::string> lines = p.TakeInfoLines();
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0], "INFO: EQUIPMENT Filter = OIII, Position = 4 of 4, Focus offset = 12");
}

TEST(ImagingGearPoller, AFailedDiscoveryKeepsTheLastKnownGear)
{
    FakeServer s;
    Rig(s);
    Poller::Timing t = Instant();
    t.full = 0ms; // every poll rediscovers the devices
    Poller p(FactoryFor(s), t, false);
    p.SetContext(AlpacaContext());
    p.PollOnce();

    s.reachable = false;
    p.PollOnce();
    p.PollOnce();
    EXPECT_EQ(p.Latest().source, Source::Alpaca); // two misses: still the last known gear
    EXPECT_TRUE(p.Latest().camera.has_value());
    p.PollOnce();
    EXPECT_EQ(p.Latest().source, Source::Unavailable); // three in a row: unavailable

    s.reachable = true;
    p.PollOnce();
    EXPECT_EQ(p.Latest().source, Source::Alpaca);
}

TEST(ImagingGearPoller, TheSnapshotNamesTheDevicesRead)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();
    Snapshot snap = p.Latest();
    EXPECT_EQ(snap.telescope->device, 0);
    EXPECT_EQ(snap.camera->device, 1);
    EXPECT_EQ(snap.filterWheel->device, 0);
    EXPECT_EQ(snap.focuser->device, 0);
    EXPECT_EQ(snap.conditions->device, 0);
}

namespace
{
// two idle connected imaging cameras: ambiguous without an override
void TwoImagingCameras(FakeServer& s)
{
    Rig(s);
    s.devices.push_back({ "Camera", 2, "Spare" });
    s.strings["camera/2/name"] = "Spare camera";
    s.bools["camera/1/connected"] = true;
    s.bools["camera/2/connected"] = true;
    s.ints["camera/2/camerastate"] = 0;
}
}

TEST(ImagingGearPoller, OverridesTakeEffectOnTheNextPoll)
{
    FakeServer s;
    TwoImagingCameras(s);
    Poller p(FactoryFor(s), Instant(), false); // full = 1 h: only a context change rediscovers
    Context ctx = AlpacaContext();
    p.SetContext(ctx);
    p.PollOnce();
    EXPECT_FALSE(p.Latest().camera.has_value());
    EXPECT_EQ(p.Latest().ambiguousCameras, 2);

    ctx.overrides.camera = 2;
    p.SetContext(ctx);
    p.PollOnce();
    ASSERT_TRUE(p.Latest().camera);
    EXPECT_EQ(p.Latest().camera->device, 2);
    EXPECT_EQ(p.Latest().camera->name, "Spare camera");
    EXPECT_EQ(p.Latest().ambiguousCameras, 0);

    ctx.overrides = Overrides();
    p.SetContext(ctx);
    p.PollOnce();
    EXPECT_FALSE(p.Latest().camera.has_value());
    EXPECT_EQ(p.Latest().ambiguousCameras, 2);
}

TEST(ImagingGearPoller, SwitchingWheelsIsNotAFilterChange)
{
    FakeServer s;
    Rig(s);
    s.devices.push_back({ "FilterWheel", 1, "EFW mini" });
    s.strings["filterwheel/1/name"] = "ZWO EFW mini";
    s.stringLists["filterwheel/1/names"] = { "L", "R", "G", "B", "Ha" };
    s.ints["filterwheel/1/position"] = 4;
    Poller p(FactoryFor(s), Instant(), false);
    Context ctx = AlpacaContext();
    ctx.overrides.filterWheel = 1;
    p.SetContext(ctx);
    p.PollOnce();
    ASSERT_TRUE(p.Latest().filterWheel);
    EXPECT_EQ(p.Latest().filterWheel->name, "ZWO EFW mini");
    EXPECT_EQ(p.Latest().filterWheel->position, 4);

    ctx.overrides.filterWheel = 0;
    p.SetContext(ctx);
    p.PollOnce();
    ASSERT_TRUE(p.Latest().filterWheel);
    EXPECT_EQ(p.Latest().filterWheel->device, 0);
    EXPECT_EQ(p.Latest().filterWheel->position, 2);
    EXPECT_TRUE(p.TakeInfoLines().empty());

    // wheel 1 doesn't answer its position: it has none, not wheel 0's
    s.ints.erase("filterwheel/1/position");
    ctx.overrides.filterWheel = 1;
    p.SetContext(ctx);
    p.PollOnce();
    ASSERT_TRUE(p.Latest().filterWheel);
    EXPECT_EQ(p.Latest().filterWheel->device, 1);
    EXPECT_FALSE(p.Latest().filterWheel->position.has_value());
    EXPECT_TRUE(p.TakeInfoLines().empty());
}

TEST(ImagingGearPoller, OverridesSetWhileThePollThreadRuns)
{
    FakeServer s;
    TwoImagingCameras(s);
    Poller::Timing t = Instant();
    t.fast = 5ms;
    Poller p(FactoryFor(s), t, true);
    Context ctx = AlpacaContext();
    p.SetContext(ctx);

    auto waitFor = [&p](const std::function<bool(const Snapshot&)>& done)
    {
        for (int i = 0; i < 400; i++)
        {
            if (done(p.Latest()))
                return true;
            std::this_thread::sleep_for(5ms);
        }
        return false;
    };
    EXPECT_TRUE(waitFor([](const Snapshot& snap) { return snap.ambiguousCameras == 2; }));
    ctx.overrides.camera = 2;
    p.SetContext(ctx);
    EXPECT_TRUE(waitFor([](const Snapshot& snap) { return snap.camera && snap.camera->device == 2; }));
}

TEST(ImagingGearPoller, SwitchingCamerasDoesNotEndAnExposure)
{
    FakeServer s;
    TwoImagingCameras(s);
    s.ints["camera/1/camerastate"] = 2; // exposing
    Poller p(FactoryFor(s), Instant(), false);
    Context ctx = AlpacaContext();
    ctx.overrides.camera = 1;
    p.SetContext(ctx);
    p.PollOnce();
    std::vector<std::string> lines = p.TakeInfoLines();
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0].rfind("INFO: IMAGING EXPOSURE start", 0), 0u) << lines[0];

    // camera 2 is idle: that is not the end of camera 1's exposure
    s.doubles["camera/2/lastexposureduration"] = 60.0;
    ctx.overrides.camera = 2;
    p.SetContext(ctx);
    p.PollOnce();
    EXPECT_TRUE(p.TakeInfoLines().empty());
}

TEST(ImagingGearPoller, AnUnreportedNameStaysEmpty)
{
    FakeServer s;
    Rig(s);
    s.strings.erase("focuser/0/name");
    Poller p(FactoryFor(s), Instant(), false);
    p.SetContext(AlpacaContext());
    p.PollOnce();
    ASSERT_TRUE(p.Latest().focuser);
    EXPECT_EQ(p.Latest().focuser->name, "");
}

// #236: once the Alpaca server changes, nothing reports the old server's gear; until the new one has been read the
// snapshot is unavailable, as before the first read
TEST(ImagingGearPoller, AServerChangeForgetsTheOldServersGear)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    Context ctx = AlpacaContext();
    p.SetContext(ctx);
    p.PollOnce();
    ASSERT_EQ(p.Latest().source, Source::Alpaca);

    ctx.port = 11112;
    p.SetContext(ctx);
    EXPECT_EQ(p.Latest().source, Source::Unavailable);
    EXPECT_EQ(p.Latest().server, "");
    EXPECT_FALSE(p.Latest().camera.has_value());

    p.PollOnce();
    EXPECT_EQ(p.Latest().source, Source::Alpaca);
    EXPECT_EQ(p.Latest().server, "AlpacaBridge 192.168.1.20:11112");

    // a change that keeps the server keeps its gear until the next poll
    ctx.overrides.camera = 1;
    p.SetContext(ctx);
    EXPECT_EQ(p.Latest().server, "AlpacaBridge 192.168.1.20:11112");
}

// #236: a poll of the old server that was under way when the server changed is not published
TEST(ImagingGearPoller, APollOfTheOldServerIsNotPublishedAfterAChange)
{
    FakeServer s;
    Rig(s);
    Poller p(FactoryFor(s), Instant(), false);
    Context ctx = AlpacaContext();
    p.SetContext(ctx);
    Context other = ctx;
    other.host = "192.168.1.21";
    s.onDiscover = [&p, &other]() { p.SetContext(other); };
    p.PollOnce(); // reads 192.168.1.20, the server changing while it does
    s.onDiscover = nullptr;
    EXPECT_EQ(p.Latest().source, Source::Unavailable);
    EXPECT_EQ(p.Latest().server, "");

    p.PollOnce();
    EXPECT_EQ(p.Latest().server, "AlpacaBridge 192.168.1.21:11111");
}

// #341: a device the server says is not connected (Alpaca 1031) is left alone until it is connected again
namespace
{
void Connect(FakeServer& s, const std::string& device, bool connected)
{
    s.bools[device + "/connected"] = connected;
    if (connected)
        s.disconnected.erase(device);
    else
        s.disconnected.insert(device);
}

struct GearPoller
{
    std::vector<std::string> log;
    Poller p;
    GearPoller(FakeServer& s, Poller::Timing t)
        : p(FactoryFor(s), t, false, [this](const std::string& line) { log.push_back(line); })
    {
        p.SetContext(AlpacaContext());
        p.PollOnce();
    }
};

Poller::Timing EveryPollIsFull()
{
    Poller::Timing t = Instant();
    t.full = 0ms;
    return t;
}
}

TEST(ImagingGearPoller, ADisconnectedDeviceIsReadOnceThenLeftAlone)
{
    FakeServer s;
    Rig(s);
    GearPoller g(s, Instant()); // full = 1 h: every later poll is a fast one
    EXPECT_TRUE(g.log.empty());
    Connect(s, "filterwheel/0", false);
    Connect(s, "focuser/0", false);
    for (int i = 0; i < 100; i++)
        g.p.PollOnce();
    EXPECT_EQ(s.notConnected, 2); // one a device; 300 before
    ASSERT_EQ(g.log.size(), 2u);
    EXPECT_EQ(g.log[0], "Imaging gear: filterwheel/0 (ZWO EFW) is not connected; not read until it is");
    EXPECT_EQ(g.log[1], "Imaging gear: focuser/0 (ZWO EAF) is not connected; not read until it is");

    // the last known gear is still reported, and nothing is taken for a move
    EXPECT_EQ(g.p.Latest().source, Source::Alpaca);
    EXPECT_EQ(g.p.Latest().filterWheel->position, 2);
    EXPECT_EQ(g.p.Latest().focuser->position, 12345);
    EXPECT_TRUE(g.p.TakeInfoLines().empty());
}

TEST(ImagingGearPoller, ARediscoveryOnlyAsksADisconnectedDeviceIfItIsConnected)
{
    FakeServer s;
    Rig(s);
    GearPoller g(s, EveryPollIsFull());
    for (const char *d : { "filterwheel/0", "focuser/0", "telescope/0", "observingconditions/0", "camera/1" })
        Connect(s, d, false);
    g.p.PollOnce();
    EXPECT_EQ(g.log.size(), 5u);
    s.reads.clear();
    s.notConnected = 0;
    for (int i = 0; i < 100; i++)
        g.p.PollOnce();
    EXPECT_EQ(s.notConnected, 0);
    EXPECT_EQ(g.log.size(), 5u);
    std::map<std::string, int> connectedOnly = { { "filterwheel/0/connected", 100 },
                                                 { "focuser/0/connected", 100 },
                                                 { "telescope/0/connected", 100 },
                                                 { "observingconditions/0/connected", 100 },
                                                 { "camera/1/connected", 100 } };
    EXPECT_EQ(s.reads, connectedOnly);
    EXPECT_EQ(g.p.Latest().filterWheel->names.size(), 4u); // kept
    EXPECT_EQ(g.p.Latest().filterWheel->position, 2);
    EXPECT_TRUE(g.p.TakeInfoLines().empty());

    // a context change (a device connected in the guider, an override) rediscovers, and keeps the back-off too
    Context ctx = AlpacaContext();
    ctx.rotator = 3;
    g.p.SetContext(ctx);
    g.p.PollOnce();
    EXPECT_EQ(s.notConnected, 0);
    EXPECT_EQ(g.log.size(), 5u);
}

TEST(ImagingGearPoller, ADeviceThatComesBackIsReadAgain)
{
    FakeServer s;
    Rig(s);
    GearPoller g(s, EveryPollIsFull());
    Connect(s, "filterwheel/0", false);
    Connect(s, "focuser/0", false);
    g.p.PollOnce();
    g.p.PollOnce();
    g.log.clear();

    // back where it was: no line in the guide log
    Connect(s, "filterwheel/0", true);
    g.p.PollOnce();
    ASSERT_EQ(g.log.size(), 1u);
    EXPECT_EQ(g.log[0], "Imaging gear: filterwheel/0 (ZWO EFW) is connected again");
    EXPECT_TRUE(g.p.TakeInfoLines().empty());

    // turned while it was away, with new filter names: one line, with the new name
    Connect(s, "filterwheel/0", false);
    g.p.PollOnce();
    s.stringLists["filterwheel/0/names"] = { "L", "R", "Ha", "SII" };
    s.ints["filterwheel/0/position"] = 3;
    g.p.PollOnce();
    EXPECT_TRUE(g.p.TakeInfoLines().empty());
    Connect(s, "filterwheel/0", true);
    s.ints["filterwheel/0/position"] = -1; // homing
    g.p.PollOnce();
    EXPECT_TRUE(g.p.TakeInfoLines().empty());
    s.ints["filterwheel/0/position"] = 3;
    g.p.PollOnce();
    std::vector<std::string> lines = g.p.TakeInfoLines();
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0], "INFO: EQUIPMENT Filter = SII, Position = 4 of 4, Focus offset = 12");
}

TEST(ImagingGearPoller, ADeviceDisconnectedFromTheStartIsReadOnceConnected)
{
    FakeServer s;
    Rig(s);
    Connect(s, "filterwheel/0", false);
    GearPoller g(s, EveryPollIsFull());
    g.p.PollOnce();
    ASSERT_TRUE(g.p.Latest().filterWheel);
    EXPECT_EQ(g.p.Latest().filterWheel->name, "ZWO EFW"); // the name needs no connection
    EXPECT_FALSE(g.p.Latest().filterWheel->position.has_value());
    EXPECT_EQ(g.log.size(), 1u);
    Connect(s, "filterwheel/0", true);
    g.p.PollOnce();
    EXPECT_EQ(g.p.Latest().filterWheel->position, 2);
    EXPECT_EQ(g.p.Latest().filterWheel->names.size(), 4u);
}

// a server that says connected and still answers NotConnected: one try a full poll, and no second log line
TEST(ImagingGearPoller, ADeviceThatOnlySaysItIsConnectedStaysAway)
{
    FakeServer s;
    Rig(s);
    s.bools["filterwheel/0/connected"] = true;
    GearPoller g(s, EveryPollIsFull());
    s.refused.insert("filterwheel/0/position");
    for (int i = 0; i < 10; i++)
        g.p.PollOnce();
    EXPECT_EQ(g.log.size(), 1u);
    EXPECT_EQ(s.notConnected, 10);
}

// other failures (a timeout, NotImplemented) are a missing value, as before: the device is read in every poll
TEST(ImagingGearPoller, OtherFailuresDoNotStopTheReads)
{
    FakeServer s;
    Rig(s);
    GearPoller g(s, Instant());
    s.ints.erase("filterwheel/0/position");
    s.refused.insert("focuser/0/temperature"); // its position still answers
    s.reads.clear();
    for (int i = 0; i < 10; i++)
        g.p.PollOnce();
    EXPECT_EQ(s.reads["filterwheel/0/position"], 10);
    EXPECT_EQ(s.reads["focuser/0/position"], 10);
    EXPECT_TRUE(g.log.empty());
    s.ints["focuser/0/position"] = 12400;
    g.p.PollOnce();
    EXPECT_EQ(g.p.TakeInfoLines().size(), 1u);
}

// one sensor of an ObservingConditions hub is away: the others are still read
TEST(ImagingGearPoller, OneDisconnectedSensorDoesNotStopTheConditions)
{
    FakeServer s;
    Rig(s);
    s.refused.insert("observingconditions/0/starfwhm");
    GearPoller g(s, EveryPollIsFull());
    s.doubles["observingconditions/0/windspeed"] = 5.0;
    g.p.PollOnce();
    EXPECT_EQ(g.p.Latest().conditions->windSpeed, 5.0);
    EXPECT_TRUE(g.log.empty());
}

TEST(ImagingGearPoller, ADisconnectedCameraKeepsItsSettingsNotItsTemperature)
{
    for (const Poller::Timing& t : { Instant(), EveryPollIsFull() }) // found gone by a fast poll, by a full one
    {
        FakeServer s;
        Rig(s);
        GearPoller g(s, t);
        Connect(s, "camera/1", false);
        g.p.PollOnce();
        s.notConnected = 0;
        for (int i = 0; i < 10; i++)
            g.p.PollOnce();
        EXPECT_EQ(s.notConnected, 0);
        EXPECT_EQ(g.log.size(), 1u);
        ASSERT_TRUE(g.p.Latest().camera);
        EXPECT_NEAR(PixelScale(g.p.Latest()).value_or(0.0), 3.10, 0.005);
        EXPECT_FALSE(g.p.Latest().camera->sensorTemp.has_value());
        EXPECT_FALSE(g.p.Latest().camera->coolerOn.has_value());
    }
}

// another server's devices with the same numbers are not this one's
TEST(ImagingGearPoller, AServerChangeForgetsWhichDevicesAreAway)
{
    FakeServer s;
    Rig(s);
    GearPoller g(s, Instant());
    Connect(s, "filterwheel/0", false);
    g.p.PollOnce();
    s.disconnected.clear(); // the other server doesn't answer `connected`
    s.bools.clear();
    Context ctx = AlpacaContext();
    ctx.port = 11112;
    g.p.SetContext(ctx);
    g.p.PollOnce();
    EXPECT_EQ(g.p.Latest().filterWheel->position, 2);
}

namespace
{
// The wheel answers NotConnected in one poll, is back at the Ha filter before the next one, and an exposure starts
std::vector<std::string> ExposureAfterTheWheelWasAway(FakeServer& s, GearPoller& g)
{
    s.ints["filterwheel/0/position"] = 0; // L
    g.p.PollOnce();
    g.p.TakeInfoLines();
    Connect(s, "filterwheel/0", false);
    g.p.PollOnce();
    Connect(s, "filterwheel/0", true);
    s.ints["filterwheel/0/position"] = 2; // Ha
    g.p.PollOnce();
    s.ints["camera/1/camerastate"] = 2;
    g.p.PollOnce();
    return g.p.TakeInfoLines();
}
}

TEST(ImagingGearPoller, AnExposureIsNotLoggedWithTheFilterAWheelHadBeforeItWasAway)
{
    FakeServer s;
    Rig(s);
    GearPoller g(s, Instant()); // asked again after 2 s: the wheel is still away for these polls
    EXPECT_EQ(ExposureAfterTheWheelWasAway(s, g),
              (std::vector<std::string> { "INFO: IMAGING EXPOSURE start, Duration = unknown, Filter = unknown" }));
}

TEST(ImagingGearPoller, AWheelThatIsBackHasNoFilterUntilItsNamesAreRead)
{
    FakeServer s;
    Rig(s);
    GearPoller g(s, EveryPollIsFull());
    Connect(s, "filterwheel/0", false);
    g.p.PollOnce();
    g.p.TakeInfoLines();
    // back with other filters, the names not answered in the first poll
    Connect(s, "filterwheel/0", true);
    std::vector<std::string> names = s.stringLists["filterwheel/0/names"];
    names[1] = "OIII";
    s.stringLists.erase("filterwheel/0/names");
    s.ints["filterwheel/0/position"] = 1;
    s.ints["camera/1/camerastate"] = 2;
    g.p.PollOnce();
    for (const std::string& line : g.p.TakeInfoLines())
        EXPECT_NE(line.find("Filter = unknown"), std::string::npos) << line;
    s.stringLists["filterwheel/0/names"] = names;
    g.p.PollOnce();
    ASSERT_TRUE(g.p.Latest().filterWheel);
    EXPECT_EQ(g.p.Latest().filterWheel->names, names);
}

TEST(ImagingGearPoller, ADeviceThatIsBackSoonIsReadWithoutWaitingForAFullPoll)
{
    FakeServer s;
    Rig(s);
    Poller::Timing t = Instant();
    t.away = 0ms; // due at every poll
    GearPoller g(s, t);
    std::vector<std::string> const lines = ExposureAfterTheWheelWasAway(s, g);
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_NE(lines[0].find("Filter = Ha"), std::string::npos) << lines[0];
    EXPECT_EQ(lines[1], "INFO: IMAGING EXPOSURE start, Duration = unknown, Filter = Ha");
}

TEST(ImagingGearPoller, AnExposureEndsWhenItsCameraIsGone)
{
    // the camera drops during an exposure and is exposing again when it is next read: two exposures, not one
    for (std::chrono::milliseconds full : { std::chrono::milliseconds(1h), 0ms }) // read again by a fast poll, by a full one
    {
        FakeServer s;
        Rig(s);
        Poller::Timing t = Instant();
        t.full = full;
        t.away = 0ms;
        GearPoller g(s, t);
        s.ints["camera/1/camerastate"] = 2;
        g.p.PollOnce();
        EXPECT_EQ(g.p.TakeInfoLines(),
                  (std::vector<std::string> { "INFO: IMAGING EXPOSURE start, Duration = unknown, Filter = Ha" }));
        Connect(s, "camera/1", false);
        for (int i = 0; i < 3; i++)
            g.p.PollOnce();
        EXPECT_EQ(g.p.TakeInfoLines(), (std::vector<std::string> { "INFO: IMAGING EXPOSURE end, Duration = unknown" }));
        Connect(s, "camera/1", true);
        for (int i = 0; i < 3; i++)
            g.p.PollOnce();
        EXPECT_EQ(g.p.TakeInfoLines(),
                  (std::vector<std::string> { "INFO: IMAGING EXPOSURE start, Duration = unknown, Filter = Ha" }));
    }
}

TEST(ImagingGearPoller, ADeviceThatIsAwayIsAskedLessAndLessOften)
{
    FakeServer s;
    Rig(s);
    Poller::Timing t = Instant();
    t.away = 10ms;
    GearPoller g(s, t);
    Connect(s, "focuser/0", false);
    g.p.PollOnce();
    s.reads.clear();
    auto const start = std::chrono::steady_clock::now();
    // at least one question, also when this process does not run for a while; none within 30 s fails below
    while (std::chrono::steady_clock::now() - start < 200ms ||
           (s.reads["focuser/0/connected"] == 0 && std::chrono::steady_clock::now() - start < 30s))
        g.p.PollOnce();
    double const elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    // after 10, 30, 70, 150 ms...
    int const asked = s.reads["focuser/0/connected"];
    EXPECT_GE(asked, 1);
    EXPECT_LE(asked, std::log2(elapsedMs / 10 + 1) + 1);
    EXPECT_EQ(s.reads.count("focuser/0/position"), 0u);
}
