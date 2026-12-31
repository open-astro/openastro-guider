/*
 *  imaging_gear_poller.cpp
 *  PHD Guiding
 *
 *  See imaging_gear_poller.h.
 */

#include "imaging_gear_poller.h"

#include <cstdio>

namespace ImagingGear
{
namespace
{
    const size_t MAX_QUEUED_LINES = 200;
    const int MAX_FAILED_DISCOVERIES = 3;

    bool SameServer(const Context& a, const Context& b)
    {
        return a.alpaca == b.alpaca && a.host == b.host && a.port == b.port;
    }

    // Fails every read once stopping, so shutdown waits for the read in
    // flight only, not the rest of the poll cycle.
    class StoppableReader : public Reader
    {
        Reader& m_r;
        const std::atomic<bool>& m_stopping;

    public:
        StoppableReader(Reader& r, const std::atomic<bool>& stopping) : m_r(r), m_stopping(stopping) { }
        bool ConfiguredDevices(std::vector<ConfiguredDevice> *d) override { return !m_stopping && m_r.ConfiguredDevices(d); }
        bool ServerName(std::string *n) override { return !m_stopping && m_r.ServerName(n); }
        bool GetString(const std::string& p, std::string *v) override { return !m_stopping && m_r.GetString(p, v); }
        bool GetDouble(const std::string& p, double *v) override { return !m_stopping && m_r.GetDouble(p, v); }
        bool GetInt(const std::string& p, int *v) override { return !m_stopping && m_r.GetInt(p, v); }
        bool GetBool(const std::string& p, bool *v) override { return !m_stopping && m_r.GetBool(p, v); }
        bool GetStringList(const std::string& p, std::vector<std::string> *v) override
        {
            return !m_stopping && m_r.GetStringList(p, v);
        }
        bool GetIntList(const std::string& p, std::vector<int> *v) override { return !m_stopping && m_r.GetIntList(p, v); }
        bool NotConnected() const override { return !m_stopping && m_r.NotConnected(); }
    };

    std::string Device(const char *type, int number)
    {
        return std::string(type) + "/" + std::to_string(number);
    }

    std::string Path(const char *type, int number, const char *property)
    {
        return Device(type, number) + "/" + property;
    }

    template<typename T, typename Get>
    std::optional<T> Read(Get get)
    {
        T value {};
        if (get(&value))
            return value;
        return std::nullopt;
    }

    std::optional<std::string> ReadString(Reader& r, const std::string& path)
    {
        return Read<std::string>([&](std::string *v) { return r.GetString(path, v); });
    }
    std::optional<double> ReadDouble(Reader& r, const std::string& path)
    {
        return Read<double>([&](double *v) { return r.GetDouble(path, v); });
    }
    std::optional<int> ReadInt(Reader& r, const std::string& path)
    {
        return Read<int>([&](int *v) { return r.GetInt(path, v); });
    }
    std::optional<bool> ReadBool(Reader& r, const std::string& path)
    {
        return Read<bool>([&](bool *v) { return r.GetBool(path, v); });
    }

    // empty when not reported: "unknown" in the log, null in get_imaging_gear
    std::string Name(Reader& r, const char *type, int number)
    {
        return ReadString(r, Path(type, number, "name")).value_or("");
    }

    // a device that is away: what was last read from it, or only its name
    template<typename T>
    T Kept(Reader& r, const char *type, int n, const std::optional<T>& last)
    {
        if (last && last->device == n)
            return *last;
        T d;
        d.device = n;
        d.name = Name(r, type, n);
        return d;
    }

    bool Exposing(const std::optional<int>& cameraState)
    {
        // ASCOM CameraState: 1 waiting, 2 exposing
        return cameraState && (*cameraState == 1 || *cameraState == 2);
    }

    // every camera except the guide camera; with several, the one that is
    // connected and exposing, else the only connected one
    std::optional<int> ChooseCamera(Reader& r, const std::vector<int>& candidates, int *ambiguous)
    {
        *ambiguous = 0;
        if (candidates.size() == 1)
            return candidates[0];
        std::vector<int> connected, exposing;
        for (int n : candidates)
        {
            if (ReadBool(r, Path("camera", n, "connected")).value_or(false))
            {
                connected.push_back(n);
                if (Exposing(ReadInt(r, Path("camera", n, "camerastate"))))
                    exposing.push_back(n);
            }
        }
        if (exposing.size() == 1)
            return exposing[0];
        if (connected.size() == 1)
            return connected[0];
        *ambiguous = (int) candidates.size();
        return std::nullopt;
    }

    // The readers set *away when the device's key property (or, for the conditions, every one of them) answers
    // NotConnected; any other failure, and NotConnected from another property alone, is only a missing value.
    Telescope ReadTelescope(Reader& r, int n, bool *away)
    {
        Telescope t;
        t.device = n;
        t.name = Name(r, "telescope", n);
        t.focalLengthM = ReadDouble(r, Path("telescope", n, "focallength"));
        *away = !t.focalLengthM && r.NotConnected();
        t.apertureM = ReadDouble(r, Path("telescope", n, "aperturediameter"));
        return t;
    }

    Camera ReadCamera(Reader& r, int n)
    {
        Camera c;
        c.device = n;
        c.name = Name(r, "camera", n);
        c.sensorName = ReadString(r, Path("camera", n, "sensorname"));
        c.sensorType = ReadInt(r, Path("camera", n, "sensortype"));
        c.pixelSizeX = ReadDouble(r, Path("camera", n, "pixelsizex"));
        c.pixelSizeY = ReadDouble(r, Path("camera", n, "pixelsizey"));
        c.sizeX = ReadInt(r, Path("camera", n, "cameraxsize"));
        c.sizeY = ReadInt(r, Path("camera", n, "cameraysize"));
        c.binX = ReadInt(r, Path("camera", n, "binx"));
        c.binY = ReadInt(r, Path("camera", n, "biny"));
        c.gain = ReadInt(r, Path("camera", n, "gain"));
        c.offset = ReadInt(r, Path("camera", n, "offset"));
        std::optional<int> mode = ReadInt(r, Path("camera", n, "readoutmode"));
        std::vector<std::string> modes;
        if (mode && r.GetStringList(Path("camera", n, "readoutmodes"), &modes) && *mode >= 0 && *mode < (int) modes.size())
            c.readoutMode = modes[*mode];
        c.coolerOn = ReadBool(r, Path("camera", n, "cooleron"));
        c.sensorTemp = ReadDouble(r, Path("camera", n, "ccdtemperature"));
        return c;
    }

    // The position readers keep the last value when a read fails, so a
    // network blip isn't taken for a move.
    void ReadFilterPosition(Reader& r, int n, FilterWheel *fw, bool *away)
    {
        std::optional<int> pos = ReadInt(r, Path("filterwheel", n, "position"));
        *away = !pos && r.NotConnected();
        if (pos)
            fw->position = *pos >= 0 ? pos : std::nullopt; // -1 while moving
    }

    // wasAway: it was not connected until now, so its filters may have been renamed since they were read
    FilterWheel ReadFilterWheel(Reader& r, int n, const std::optional<FilterWheel>& last, bool wasAway, bool *away)
    {
        FilterWheel fw;
        if (last && last->device == n)
            fw = *last; // what a failed read leaves: the names too, or a wheel that comes back has no filter
        fw.device = n;
        fw.name = Name(r, "filterwheel", n);
        bool const names = r.GetStringList(Path("filterwheel", n, "names"), &fw.names);
        bool const offsets = r.GetIntList(Path("filterwheel", n, "focusoffsets"), &fw.focusOffsets);
        ReadFilterPosition(r, n, &fw, away);
        if (wasAway && !*away)
        {
            if (!names)
                fw.names.clear();
            if (!offsets)
                fw.focusOffsets.clear();
        }
        return fw;
    }

    void ReadRotatorPosition(Reader& r, int n, Rotator *rot, bool *away)
    {
        std::optional<double> pos = ReadDouble(r, Path("rotator", n, "position"));
        *away = !pos && r.NotConnected();
        if (*away)
            return;
        if (pos)
            rot->position = pos;
        if (std::optional<double> v = ReadDouble(r, Path("rotator", n, "mechanicalposition")))
            rot->mechanicalPosition = v;
    }

    Rotator ReadRotator(Reader& r, int n, const std::optional<Rotator>& last, bool *away)
    {
        Rotator rot;
        rot.device = n;
        if (last && last->device == n)
        {
            rot.position = last->position;
            rot.mechanicalPosition = last->mechanicalPosition;
        }
        rot.name = Name(r, "rotator", n);
        rot.reverse = ReadBool(r, Path("rotator", n, "reverse"));
        ReadRotatorPosition(r, n, &rot, away);
        return rot;
    }

    void ReadFocuserPosition(Reader& r, int n, Focuser *f, bool *away)
    {
        std::optional<int> pos = ReadInt(r, Path("focuser", n, "position"));
        *away = !pos && r.NotConnected();
        if (*away)
            return;
        if (pos)
            f->position = pos;
        if (std::optional<double> v = ReadDouble(r, Path("focuser", n, "temperature")))
            f->temperature = v;
    }

    // the last settled positions, for change detection: a wheel that is
    // moving (no position) keeps the filter it was last seen at
    Snapshot KeepSettled(const Snapshot& reported, const Snapshot& latest)
    {
        Snapshot cur = latest;
        if (reported.filterWheel && cur.filterWheel && cur.filterWheel->device == reported.filterWheel->device &&
            !cur.filterWheel->position)
            cur.filterWheel->position = reported.filterWheel->position;
        if (reported.rotator && cur.rotator && cur.rotator->device == reported.rotator->device && !cur.rotator->position)
            cur.rotator->position = reported.rotator->position;
        if (reported.focuser && cur.focuser && cur.focuser->device == reported.focuser->device && !cur.focuser->position)
            cur.focuser->position = reported.focuser->position;
        return cur;
    }

    Focuser ReadFocuser(Reader& r, int n, const std::optional<Focuser>& last, bool *away)
    {
        Focuser f;
        f.device = n;
        if (last && last->device == n)
        {
            f.position = last->position;
            f.temperature = last->temperature;
        }
        f.name = Name(r, "focuser", n);
        ReadFocuserPosition(r, n, &f, away);
        return f;
    }

    Conditions ReadConditions(Reader& r, int n, bool *away)
    {
        Conditions oc;
        oc.device = n;
        oc.name = Name(r, "observingconditions", n);
        bool any = false, refused = false;
        auto get = [&](const char *property)
        {
            std::optional<double> v = ReadDouble(r, Path("observingconditions", n, property));
            any |= v.has_value();
            refused |= !v && r.NotConnected();
            return v;
        };
        oc.starFwhm = get("starfwhm");
        oc.windSpeed = get("windspeed");
        oc.windGust = get("windgust");
        oc.temperature = get("temperature");
        oc.humidity = get("humidity");
        oc.dewPoint = get("dewpoint");
        oc.pressure = get("pressure");
        oc.cloudCover = get("cloudcover");
        oc.skyQuality = get("skyquality");
        *away = refused && !any;
        return oc;
    }

    // wheelAway: the position is the one it had when it was last read, not the exposure's
    std::string FilterSuffix(const Snapshot& s, bool wheelAway)
    {
        if (!s.filterWheel)
            return "";
        const FilterWheel& fw = *s.filterWheel;
        if (!wheelAway && fw.position && *fw.position >= 0 && *fw.position < (int) fw.names.size())
            return ", Filter = " + CleanText(fw.names[*fw.position]);
        return ", Filter = unknown";
    }
}

Poller::Poller(ReaderFactory factory, Timing timing, bool startThread, LogFn log)
    : m_factory(std::move(factory)), m_timing(timing), m_log(std::move(log)), m_lastConditions(std::chrono::steady_clock::now())
{
    if (startThread)
        m_thread = std::thread(&Poller::Run, this);
}

Poller::~Poller()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
        m_stopping = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void Poller::SetContext(const Context& ctx)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (ctx == m_context)
            return;
        // another server's gear is not this one's: unavailable until it has been read (#236)
        if (!SameServer(ctx, m_context))
            m_latest = Snapshot();
        m_context = ctx;
        m_contextChanged = true;
    }
    m_wake.notify_all();
}

Snapshot Poller::Latest() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_latest;
}

std::vector<std::string> Poller::TakeInfoLines()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> lines(m_lines.begin(), m_lines.end());
    m_lines.clear();
    return lines;
}

void Poller::Publish(const Context& polled, const Snapshot& snap, std::vector<std::string> lines)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!SameServer(polled, m_context))
        return; // the server changed while it was read (#236); the next poll reads the new one
    m_latest = snap;
    for (std::string& line : lines)
        m_lines.push_back(std::move(line));
    while (m_lines.size() > MAX_QUEUED_LINES)
        m_lines.pop_front();
}

bool Poller::Due(Reader& r, const std::string& device) const
{
    // Connected is the one property a disconnected device answers without an error; it is only ever read
    return !m_away.count(device) || ReadBool(r, device + "/connected").value_or(false);
}

void Poller::SetAway(const std::string& device, const std::string& name, bool away)
{
    if (away ? !m_away.insert({ device, { std::chrono::steady_clock::now() + m_timing.away, m_timing.away } }).second
             : m_away.erase(device) == 0)
        return; // no change
    if (!m_log)
        return;
    std::string line = "Imaging gear: " + device + " (" + (name.empty() ? "unknown" : name) + ") ";
    m_log(line + (away ? "is not connected; not read until it is" : "is connected again"));
}

bool Poller::AnyBack(Reader& r)
{
    const auto now = std::chrono::steady_clock::now();
    bool back = false;
    for (auto& [device, a] : m_away)
    {
        if (now < a.ask || a.step >= m_timing.full) // the full polls ask from then on
            continue;
        a.step *= 2;
        a.ask = now + a.step;
        back |= ReadBool(r, device + "/connected").value_or(false);
    }
    return back;
}

std::chrono::milliseconds Poller::PollOnce()
{
    Context ctx;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ctx = m_context;
    }
    auto now = std::chrono::steady_clock::now();

    if (!ctx.alpaca)
    {
        m_reader.reset();
        m_work = Snapshot();
        m_reported = Snapshot();
        m_work.source = Source::NotAlpaca;
        m_exposing = false;
        m_needFull = true;
        m_away.clear();
        Publish(ctx, m_work, {});
        return m_timing.fast;
    }

    if (!m_reader || ctx != m_readerContext)
    {
        if (m_readerContext.host != ctx.host || m_readerContext.port != ctx.port)
        {
            m_work = Snapshot(); // another server's gear is no "last known" value
            m_reported = Snapshot();
            m_failedDiscoveries = 0;
            m_away.clear();
        }
        m_reader = m_factory(ctx.host, ctx.port);
        m_readerContext = ctx;
        m_needFull = true;
    }
    StoppableReader r(*m_reader, m_stopping);
    bool away = false;
    const std::optional<Camera> lastCamera = m_work.camera;
    bool readCamera = m_camera && !m_away.count(Device("camera", *m_camera));

    if (m_needFull || now - m_lastFull >= m_timing.full || AnyBack(r))
    {
        std::vector<ConfiguredDevice> devices;
        if (!r.ConfiguredDevices(&devices))
        {
            // one slow answer shouldn't blank the gear: keep the last known
            // snapshot until several discoveries in a row have failed
            m_needFull = true;
            if (++m_failedDiscoveries < MAX_FAILED_DISCOVERIES && m_work.source == Source::Alpaca)
                return m_timing.retry;
            m_work = Snapshot();
            m_reported = Snapshot();
            m_work.source = Source::Unavailable;
            m_exposing = false;
            m_needFull = true;
            Publish(ctx, m_work, {});
            return m_timing.retry;
        }

        Snapshot s;
        s.source = Source::Alpaca;
        std::string name;
        if (!r.ServerName(&name) || name.empty())
            name = "Alpaca";
        s.server = name + " " + ctx.host + ":" + std::to_string(ctx.port);

        m_selection = SelectDevices(devices, ctx.guideCamera, ctx.telescope, ctx.rotator, ctx.overrides);
        std::optional<int> camera = ChooseCamera(r, m_selection.cameraCandidates, &s.ambiguousCameras);
        if (camera != m_camera)
            m_exposing = false; // another camera's exposure is no end or start of this one's
        m_camera = camera;
        // reads a device, unless it is away
        auto refresh = [&](auto& dest, const auto& last, const std::optional<int>& n, const char *type, auto read)
        {
            if (!n)
                return;
            if (!Due(r, Device(type, *n)))
            {
                dest = Kept(r, type, *n, last);
                return;
            }
            dest = read(*n);
            SetAway(Device(type, *n), dest->name, away);
        };
        refresh(s.telescope, m_work.telescope, m_selection.telescope, "telescope",
                [&](int n) { return ReadTelescope(r, n, &away); });
        // its CameraState, read below in every poll, says whether the camera is away
        if (m_camera)
        {
            readCamera = Due(r, Device("camera", *m_camera));
            s.camera = readCamera ? ReadCamera(r, *m_camera) : Kept(r, "camera", *m_camera, m_work.camera);
        }
        refresh(s.filterWheel, m_work.filterWheel, m_selection.filterWheel, "filterwheel", [&](int n)
                { return ReadFilterWheel(r, n, m_work.filterWheel, m_away.count(Device("filterwheel", n)) > 0, &away); });
        refresh(s.rotator, m_work.rotator, m_selection.rotator, "rotator",
                [&](int n) { return ReadRotator(r, n, m_work.rotator, &away); });
        refresh(s.focuser, m_work.focuser, m_selection.focuser, "focuser",
                [&](int n) { return ReadFocuser(r, n, m_work.focuser, &away); });
        refresh(s.conditions, m_work.conditions, m_selection.conditions, "observingconditions",
                [&](int n) { return ReadConditions(r, n, &away); });

        m_work = s;
        m_lastFull = now;
        m_failedDiscoveries = 0;
        m_needFull = false;
    }
    else
    {
        auto update = [&](auto& dev, const char *type, auto read)
        {
            if (!dev || m_away.count(Device(type, dev->device)))
                return;
            read(r, dev->device, &*dev, &away);
            SetAway(Device(type, dev->device), dev->name, away);
        };
        update(m_work.filterWheel, "filterwheel", ReadFilterPosition);
        update(m_work.rotator, "rotator", ReadRotatorPosition);
        update(m_work.focuser, "focuser", ReadFocuserPosition);
    }

    std::vector<std::string> lines = EquipmentChangeLines(m_reported, m_work);
    m_reported = KeepSettled(m_reported, m_work);

    if (m_camera && readCamera)
    {
        std::optional<int> state = ReadInt(r, Path("camera", *m_camera, "camerastate"));
        away = !state && r.NotConnected();
        SetAway(Device("camera", *m_camera), m_work.camera->name, away);
        if (away)
        {
            // its settings as last read, whichever poll found it gone; its live readings are unknown
            if (lastCamera && lastCamera->device == *m_camera)
                m_work.camera = lastCamera;
            m_work.camera->coolerOn.reset();
            m_work.camera->sensorTemp.reset();
            // It can be exposing again by the time it is read again, and that is another exposure
            if (m_exposing)
                lines.push_back("INFO: IMAGING EXPOSURE end, Duration = unknown");
            m_exposing = false;
        }
        if (state)
        {
            bool exposing = Exposing(state);
            if (exposing && !m_exposing)
                lines.push_back(
                    "INFO: IMAGING EXPOSURE start, Duration = unknown" +
                    FilterSuffix(m_work,
                                 m_work.filterWheel && m_away.count(Device("filterwheel", m_work.filterWheel->device))));
            else if (!exposing && m_exposing)
            {
                std::optional<double> d = ReadDouble(r, Path("camera", *m_camera, "lastexposureduration"));
                char buf[64];
                snprintf(buf, sizeof(buf), "%.1f s", d.value_or(0.0));
                lines.push_back(std::string("INFO: IMAGING EXPOSURE end, Duration = ") + (d ? buf : "unknown"));
            }
            m_exposing = exposing;
        }
    }
    else if (!m_camera)
        m_exposing = false;

    if (m_work.conditions && now - m_lastConditions >= m_timing.conditions)
    {
        lines.push_back(ConditionsLine(m_work));
        m_lastConditions = now;
    }

    Publish(ctx, m_work, std::move(lines));
    return m_timing.fast;
}

void Poller::Run()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    while (!m_stop)
    {
        lock.unlock();
        std::chrono::milliseconds wait = PollOnce();
        lock.lock();
        m_wake.wait_for(lock, wait, [this] { return m_stop || m_contextChanged; });
        m_contextChanged = false;
    }
}
}
