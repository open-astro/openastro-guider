/*
 *  phd.cpp
 *  PHD Guiding
 *
 *  Created by Craig Stark.
 *  Copyright (c) 2006-2010 Craig Stark.
 *  All rights reserved.
 *
 *  This source code is distributed under the following "BSD" license
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *    Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *    Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *    Neither the name of Craig Stark, Stark Labs nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include "phd.h"

#include "controller_host.h"
#include "instance_lock.h"

#include <curl/curl.h>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <wx/cmdline.h>
#include <wx/crt.h>
#include <wx/evtloop.h>
#include <wx/snglinst.h>

// #define DEVBUILD

// Globals

PhdConfig *pConfig = nullptr;
Mount *pMount = nullptr;
Mount *pSecondaryMount = nullptr;
Scope *pPointingSource = nullptr;
MyFrame *pFrame = nullptr;
GuideCamera *pCamera = nullptr;

DebugLog Debug;
GuidingLog GuideLog;

static const wxCmdLineEntryDesc cmdLineDesc[] = {
    { wxCMD_LINE_SWITCH, "?", "help", "display this help and exit" },
    { wxCMD_LINE_SWITCH, "g", "gui", "deprecated: there is no window any more (accepted for compatibility)" },
    { wxCMD_LINE_OPTION, nullptr, "display", "deprecated: there is no X display any more (accepted and ignored)",
      wxCMD_LINE_VAL_STRING, wxCMD_LINE_PARAM_OPTIONAL },
    { wxCMD_LINE_SWITCH, "a", "auto-connect", "auto-connect the selected equipment on startup" },
    { wxCMD_LINE_SWITCH, "H", "headless", "deprecated: headless is now the default (accepted for compatibility)" },
    { wxCMD_LINE_SWITCH, "A", "headless-auto-connect", "deprecated alias for --auto-connect" },
    { wxCMD_LINE_OPTION, "i", "instanceNumber", "sets the PHD2 instance number (default = 1)", wxCMD_LINE_VAL_NUMBER,
      wxCMD_LINE_PARAM_OPTIONAL },
    { wxCMD_LINE_OPTION, "l", "load", "load settings from file and exit", wxCMD_LINE_VAL_STRING, wxCMD_LINE_PARAM_OPTIONAL },
    { wxCMD_LINE_SWITCH, "R", "Reset", "Reset all PHD2 settings to default values" },
    { wxCMD_LINE_OPTION, "s", "save", "save settings to file and exit", wxCMD_LINE_VAL_STRING, wxCMD_LINE_PARAM_OPTIONAL },
    { wxCMD_LINE_SWITCH, "v", "version", "print the program version and exit" },
    { wxCMD_LINE_NONE }
};

enum ConfigOp
{
    CONFIG_OP_NONE,
    CONFIG_OP_SAVE,
    CONFIG_OP_LOAD,
};
static ConfigOp s_configOp = CONFIG_OP_NONE;
static wxString s_configPath;
static bool s_guiIgnored = false; // --gui was given (#115 S6.9)
static bool s_displayIgnored = false; // --display was given (#115 S9.2): the wxGTK build took it, the console app ignores it

// A console application (#115 S8.2): wxBase's event loop, no GTK and no X display
wxIMPLEMENT_APP_CONSOLE(PhdApp);

static void DisableOSXAppNap() { }

// ------------------------  Phd App stuff -----------------------------

struct ExecFuncThreadEvent;
wxDEFINE_EVENT(EXEC_IN_MAIN_THREAD_EVENT, ExecFuncThreadEvent);

struct ExecFuncThreadEvent : public wxThreadEvent
{
    std::function<void()> func;
    ExecFuncThreadEvent(std::function<void()> func_) : wxThreadEvent(EXEC_IN_MAIN_THREAD_EVENT), func(func_) { }
};

PhdApp::PhdApp()
{
    m_resetConfig = false;
    m_headlessAutoConnect = false;
    m_instanceNumber = 1;

    Bind(EXEC_IN_MAIN_THREAD_EVENT, [](ExecFuncThreadEvent& evt) { evt.func(); });
};

// The single-instance lock for this instance. Under systemd it goes in the
// unit's RuntimeDirectory (#135): /run is a tmpfs and systemd removes the
// directory whenever the service stops, so a lock left by a power loss can't
// name a PID that a process of the next boot has reused. Elsewhere it stays
// where wx puts it by default, the home directory. OnInit and HandleRestart
// must both use this (with the same instance number) so the restart helper
// waits on the lock of the instance it restarts. A run outside systemd, even
// as the service user, does not see the daemon's lock in /run.
wxSingleInstanceChecker *PhdApp::CreateInstanceChecker() const
{
    wxString dir(InstanceLock::LockDir(getenv("RUNTIME_DIRECTORY")));
    return new wxSingleInstanceChecker(wxString::Format("%s.%ld", GetAppName(), m_instanceNumber), dir);
}

void PhdApp::HandleRestart()
{
    // copy command-line args skipping "restart"
    wchar_t **targv = new wchar_t *[argc * sizeof(*targv)];
    targv[0] = wxStrdup(argv[0].wc_str());
    int src = 2, dst = 1;
    while (src < argc)
        targv[dst++] = wxStrdup(argv[src++].wc_str());
    targv[dst] = 0;

    // This runs before wxApp::OnInit parses the command line, so take -i from
    // the parent's arguments here; otherwise the helper would wait on instance
    // 1's lock whatever instance is restarting (#135).
    wxCmdLineParser parser(dst, targv);
    OnInitCmdLine(parser);
    if (parser.Parse(false) == 0)
        (void) parser.Found("i", &m_instanceNumber);

    // wait until prev instance (parent) terminates
    while (true)
    {
        std::unique_ptr<wxSingleInstanceChecker> si(CreateInstanceChecker());
        if (!si->IsAnotherRunning())
            break;
        wxMilliSleep(200);
    }

    // launch a new instance
    wxExecute(targv, wxEXEC_ASYNC);

    // exit the helper instance
    wxExit();
}

void PhdApp::RestartApp()
{
    // copy command-line args inserting "restart" as the first arg
    wchar_t **targv = new wchar_t *[(argc + 2) * sizeof(*targv)];
    targv[0] = wxStrdup(argv[0].wc_str());
    targv[1] = wxStrdup(_T("restart"));
    int src = 1, dst = 2;
    while (src < argc)
        targv[dst++] = wxStrdup(argv[src++].wc_str());
    targv[dst] = 0;

    // launch the restart process
    wxExecute(targv, wxEXEC_ASYNC);

    // gracefully exit this instance
    TerminateApp();
}

namespace
{
// Set by the async-signal handler; polled on the main thread by the timer
// below. A signal handler must not touch wx/heap state, so it only flips this.
volatile sig_atomic_t s_shutdownSignal = 0;

extern "C" void HandleTermSignal(int sig)
{
    s_shutdownSignal = sig;
}

// Polls the signal flag and runs a graceful shutdown (the same path as the
// JSON-RPC `shutdown` command: camera/mount disconnect, guide-log summary,
// config flush) on the main thread. Without this, `systemctl stop` (SIGTERM)
// kills the daemon with the default disposition and none of that runs.
void CheckShutdownSignal()
{
    if (s_shutdownSignal)
    {
        int sig = s_shutdownSignal;
        s_shutdownSignal = 0;
        Debug.Write(wxString::Format("received signal %d, shutting down gracefully\n", sig));
        wxGetApp().TerminateApp();
    }
}

// Not a wxTimer, which stands still when the wall clock is set back (#369). Stopped before the main loop ends
SteadyTimer s_signalWatchTimer(CheckShutdownSignal, PhdApp::PostToMainThread);
} // namespace

void PhdApp::PostToMainThread(const std::function<void()>& call)
{
    wxGetApp().CallAfter(call);
}

static void IdleClosing(wxIdleEvent& evt)
{
    Debug.Write("IdleClosing\n");

    // If a modal dialog box is up then the app will crash if we try to close pFrame,
    // As a workaround keep exiting any nested event loops until we get back to the
    // main event loop, then close pFrame

    wxEventLoopBase *el = wxEventLoopBase::GetActive();
    if (!el->IsMain())
    {
        el->Exit(-1);
        evt.RequestMore();
        return;
    }

    wxGetApp().Unbind(wxEVT_IDLE, &IdleClosing);

    // #115 S6.8: a second request (a signal, or a shutdown RPC queued before the servers stopped) that got here after
    // the frame was deleted, or after it shut down, has nothing left to do
    if (!pFrame || pFrame->IsShutDown())
    {
        s_signalWatchTimer.Stop();
        return;
    }

    // #115 S6.8/S6.9: the exit sequence, then the frame's deletion and the exit from the main loop. MyFrame is a plain
    // wxEvtHandler: it has no native window, so there is no Destroy() and no window events to wait for, and no last
    // window whose deletion would end the main loop
    pFrame->Shutdown();
    // nothing posts to the frame once Shutdown() has stopped the servers and the worker threads; drop anything already
    // queued for it (~wxEvtHandler does too) so no event can reach it after the delete
    pFrame->DeletePendingEvents();
    delete pFrame;
    pFrame = nullptr;
    s_signalWatchTimer.Stop(); // its thread wakes up the main loop, which is deleted when it ends
    wxGetApp().ExitMainLoop();
}

void PhdApp::TerminateApp()
{
    // IdleClosing may not run if phd2 is sitting idle when the client invokes shutdown.
    // As a workaround pump some timer event messages to keep the event loop from stalling
    // and ensure that IdleClosing runs.

    s_signalWatchTimer.Start(20);

    wxGetApp().Bind(wxEVT_IDLE, &IdleClosing);
    wxGetApp().WakeUpIdle();
}

static wxString GetOsDescription()
{
    return wxGetOsDescription();
}

static void OpenLogs(bool rollover)
{
    bool debugEnabled = rollover ? Debug.IsEnabled() : true;
    bool forceDebugOpen = rollover ? true : false;
    Debug.InitDebugLog(debugEnabled, forceDebugOpen);

    Debug.Write("OpenAstro Alpaca Support\n");
    Debug.Write(wxString::Format("PHD2 version %s %s execution with:\n", FULLVER, rollover ? "continues" : "begins"));
    Debug.Write(wxString::Format("   %s\n", GetOsDescription()));
    Debug.Write(wxString::Format("   %s\n", wxGetLinuxDistributionInfo().Description));
    Debug.Write(wxString::Format("   %s\n", wxVERSION_STRING));
    float dummy;
    Debug.Write(wxString::Format("   cfitsio %.2lf\n", ffvers(&dummy)));
#if defined(CV_VERSION)
    // CV_VERSION is a string literal from <opencv2/core/version.hpp>; cppcheck
    // doesn't parse that header and mis-types it as int.
    // cppcheck-suppress invalidPrintfArgType_s
    Debug.Write(wxString::Format("   opencv %s\n", CV_VERSION));
#endif

    if (rollover)
    {
        bool guideEnabled = GuideLog.IsEnabled();
        GuideLog.CloseGuideLog();
        GuideLog.EnableLogging(guideEnabled);
    }
    else
        GuideLog.EnableLogging(true);
}

struct LogToStderr
{
    wxLog *m_prev;
    LogToStderr() { m_prev = wxLog::SetActiveTarget(new wxLogStderr()); }
    ~LogToStderr() { delete wxLog::SetActiveTarget(m_prev); }
};

// A log class for duplicating wxWidgets error messages to the debug log
//
struct EarlyLogger : public wxLog
{
    bool m_closed;
    wxLog *m_prev;
    wxString m_buf;
    EarlyLogger() : m_closed(false)
    {
        wxASSERT(wxThread::IsMain());
        m_prev = wxLog::SetActiveTarget(this);
        DisableTimestamp();
    }
    ~EarlyLogger() { Close(); }
    void Close()
    {
        if (m_closed)
            return;

        wxLog::SetActiveTarget(m_prev);
        m_prev = nullptr;

        if (!m_buf.empty())
        {
            if (Debug.IsOpened())
                Debug.Write(wxString::Format("wx error: %s\n", m_buf));

            wxLogError(m_buf);

            m_buf.clear();
        }

        m_closed = true;
    }
    // Startup failed (#135): send the deferred messages to stderr, which the
    // journal captures under systemd, instead of the default GUI target.
    // wxEntryCleanup flushes the active target, and wxLogGui flushes into a
    // modal message box that nobody can dismiss on the daemon's Xvfb display,
    // so the process would hang instead of exiting for Restart=on-failure.
    void CloseToStderr()
    {
        if (m_closed)
            return;
        // A target that existed before OnInit; anything it still holds is
        // dropped rather than shown in a modal box.
        delete m_prev;
        m_prev = new wxLogStderr();
        // m_buf already has each message's "Error: " prefix; passing it back
        // through wxLogError would print a second one.
        wxString buf;
        buf.swap(m_buf);
        Close();
        if (!buf.empty())
            wxMessageOutputStderr().Output(buf);
    }
    void DoLogText(const wxString& msg) override
    {
        if (!m_buf.empty() && *m_buf.rbegin() != '\n')
            m_buf += '\n';
        m_buf += msg;
    }
};

bool PhdApp::OnInit()
{

    // capture wx error messages until the debug log has been opened
    EarlyLogger logger;

    // Vendor + app name determine wxConfig + wxStandardPaths locations and the
    // wxSingleInstanceChecker lock name below. Pre-2.0.0 this fork wrote to
    // upstream PHD2's location (StarkLabs / PHD2|phd2), which meant running
    // both apps shared settings (and Inno Setup's uninsdeletekey on the
    // StarkLabs key would wipe upstream's HKCU on uninstall). 2.0.0 moves to
    // an OpenAstro-specific namespace; PhdConfig's constructor handles the
    // one-time migration from the legacy location.
    //
    // These must be set BEFORE the wxSingleInstanceChecker construction below:
    // GetAppName() falls back to the executable basename if SetAppName hasn't
    // been called yet. If the basename collides with upstream PHD2's, both apps
    // end up taking the lock named "phd2.1" — the second one to launch hits
    // "PHD2 instance 1 is already running". HandleRestart's checker must name
    // the same lock as ours, so they are set before it too.
    SetVendorName(_T("OpenAstro"));
    // use SetAppName() to ensure the local data directory is found even if the name of the executable is changed
    SetAppName(_T("openastro-guider"));

    if (argc > 1 && argv[1] == _T("restart"))
        HandleRestart(); // exits

    if (!wxAppConsole::OnInit())
    {
        logger.CloseToStderr();
        return false;
    }

    m_instanceChecker = CreateInstanceChecker();
    if (m_instanceChecker->IsAnotherRunning())
    {
        wxLogError(wxString::Format(_("PHD2 instance %ld is already running. Use the "
                                      "-i INSTANCE_NUM command-line option to start a different instance."),
                                    m_instanceNumber));
        delete m_instanceChecker; // OnExit() won't be called if we return false
        m_instanceChecker = 0;
        logger.CloseToStderr();
        return false;
    }

#ifndef DEBUG
# if (wxMAJOR_VERSION > 2 || wxMINOR_VERSION > 8)
    wxDisableAsserts();
# endif
#endif
    pConfig = new PhdConfig(m_instanceNumber);

    if (s_configOp == CONFIG_OP_LOAD)
    {
        bool err = pConfig->RestoreAll(s_configPath);

        // the config is ordinarily flushed to disk when we exit
        // gracefully and the pConfig object is destroyed, but the
        // following call to exit() bypasses ordinary cleanup and we
        // need to explicitly flush the config to disk before exiting
        if (!err)
            err = !pConfig->Flush();

        ::exit(err ? 1 : 0);
        return false;
    }
    else if (s_configOp == CONFIG_OP_SAVE)
    {
        bool err = pConfig->SaveAll(s_configPath);
        ::exit(err ? 1 : 0);
        return false;
    }

    m_logFileTime = DebugLog::GetLogFileTime(); // GetLogFileTime implements grouping by imaging-day, the 24-hour period
                                                // starting at 09:00 am local time
    OpenLogs(false /* not for rollover */);

    logger.Close(); // writes any deferrred error messages to the debug log

    if (s_guiIgnored)
        Debug.Write("--gui is ignored: there is no window any more\n");
    if (s_displayIgnored)
        Debug.Write("--display is ignored: there is no X display any more\n");

    DisableOSXAppNap();

    curl_global_init(CURL_GLOBAL_DEFAULT);

    if (m_resetConfig)
    {
        ResetConfiguration();
    }

    // on Linux look in the build tree first, otherwise use the system location
    m_resourcesDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath() + "/share/phd2";
    if (!wxDirExists(m_resourcesDir))
    {
        m_resourcesDir = wxStandardPaths::Get().GetResourcesDir();
        // GetResourcesDir() derives from the app name (<prefix>/share/openastro-guider),
        // but the .deb installs resources under <prefix>/share/phd2; fall back
        // to the sibling phd2 dir when the app-name dir does not exist
        if (!wxDirExists(m_resourcesDir))
        {
            wxFileName parent = wxFileName::DirName(m_resourcesDir); // DirName tolerates a trailing separator
            parent.RemoveLastDir();
            wxString sibling = parent.GetPath() + PATHSEPSTR + _T("phd2");
            if (wxDirExists(sibling))
            {
                Debug.Write(
                    wxString::Format("resources: app-name dir %s missing, using sibling %s\n", m_resourcesDir, sibling));
                m_resourcesDir = sibling;
            }
        }
    }

    wxString ldir = GetLocalesDir();
    Debug.Write(wxString::Format("locale: using dir %s exists=%d\n", ldir, wxDirExists(ldir)));
    wxLocale::AddCatalogLookupPathPrefix(ldir);

    int langid = pConfig->Global.GetInt("/wxLanguage", wxLANGUAGE_DEFAULT);
    bool ok = m_locale.Init(langid);
    Debug.Write(wxString::Format("locale: initialized with lang id %d (r=%d)\n", langid, ok));
    if (!m_locale.AddCatalog(PHD_MESSAGES_CATALOG))
    {
        Debug.Write(wxString::Format("locale: AddCatalog(%s) failed\n", PHD_MESSAGES_CATALOG));
    }
    wxSetlocale(LC_NUMERIC, "C");

    wxTranslations::Get()->SetLanguage((wxLanguage) langid);
    Debug.Write(wxString::Format("locale: wxTranslations language set to %d\n", langid));

    Debug.RemoveOldFiles();
    GuideLog.RemoveOldFiles();

    pConfig->InitializeProfile();

    // The event/JSON-RPC server is always enabled: it is the daemon's only interface.
    pConfig->Global.SetBoolean("/ServerMode", true);

    PhdController::OnAppInit(ProductionControllerHost());

    ImageLogger::Init();

    pFrame = new MyFrame();

    // The profile's camera, mount and rotator, now that pFrame is set: their constructors call through it (the Scope
    // constructor's NotifyGuidingParam, #168).
    pFrame->pEquipment->LoadFromProfile();

    // Graceful shutdown on `systemctl stop` (SIGTERM) and Ctrl-C (SIGINT).
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = HandleTermSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    if (!s_signalWatchTimer.Start(100))
        Debug.Write("cannot start the thread that watches for a shutdown signal\n");

    if (m_headlessAutoConnect)
    {
        wxString errMsg;
        bool error = pFrame->pEquipment->ConnectAll(&errMsg);
        if (error)
            Debug.Write(wxString::Format("headless: auto-connect failed: %s\n", errMsg));
        else
            Debug.Write("headless: auto-connect succeeded\n");
    }

    return true;
}

int PhdApp::OnExit()
{
    s_signalWatchTimer.Stop();

    assert(!pMount);
    assert(!pSecondaryMount);
    assert(!pCamera);

    ImageLogger::Destroy();

    PhdController::OnAppExit();

    delete pConfig;
    pConfig = nullptr;

    curl_global_cleanup();

    delete m_instanceChecker;
    m_instanceChecker = nullptr;

    return wxAppConsole::OnExit();
}

void PhdApp::OnInitCmdLine(wxCmdLineParser& parser)
{
    parser.SetDesc(cmdLineDesc);
    parser.SetSwitchChars(wxT("-"));
}

bool PhdApp::OnCmdLineParsed(wxCmdLineParser& parser)
{
    if (parser.Found("?"))
    {
        parser.Usage();
        ::exit(0);
    }
    else if (parser.Found("v"))
    {
        wxPrintf("%s\n", FULLVER);
        ::exit(0);
    }

    (void) parser.Found("i", &m_instanceNumber);
    // The guiding daemon is always headless: there is no window to show since
    // #115 S6.9. --gui and --headless are still accepted (no-ops) so existing
    // scripts/units don't break; --gui gets a warning. Since #115 S8.2 it is a
    // console application: there is no GUI toolkit to start.
    s_guiIgnored = parser.Found("gui");
    if (s_guiIgnored)
        wxMessageOutputStderr().Printf("warning: --gui is ignored: there is no window any more\n");
    // the wxGTK build took --display=<X display> itself; keep accepting it so an old unit or script still starts
    wxString display;
    s_displayIgnored = parser.Found("display", &display);
    if (s_displayIgnored)
        wxMessageOutputStderr().Printf("warning: --display is ignored: there is no X display any more\n");
    m_headlessAutoConnect = parser.Found("auto-connect") || parser.Found("headless-auto-connect");

    if (parser.Found("l", &s_configPath))
        s_configOp = CONFIG_OP_LOAD;
    if (parser.Found("s", &s_configPath))
        s_configOp = CONFIG_OP_SAVE;

    m_resetConfig = parser.Found("R");

    return true;
}

bool PhdApp::Yield(bool onlyIfNeeded)
{
    bool bReturn = !onlyIfNeeded;

    if (wxThread::IsMain())
    {
        // wxConsoleEventLoop's own Yield (wx 3.2) only processes the queued wx events and the idle handlers: unlike
        // the GTK loop's, it dispatches no socket event and no timer. The dark builds rely on that to answer progress
        // polls between frames, so dispatch what is ready first, as the GTK loop did (#115 S8.2). Bounded, so steady
        // traffic cannot keep the caller here.
        wxEventLoopBase *loop = wxEventLoopBase::GetActive();
        if (loop && !(onlyIfNeeded && loop->IsYielding()))
        {
            enum
            {
                MAX_DISPATCHES = 100
            };
            for (int i = 0; i < MAX_DISPATCHES && loop->DispatchTimeout(0) > 0; i++)
                ;
        }
        bReturn = wxAppConsole::Yield(onlyIfNeeded);
    }

    return bReturn;
}

void PhdApp::ExecInMainThread(std::function<void()> func)
{
    if (wxThread::IsMain())
    {
        func();
    }
    else
    {
        wxQueueEvent(&wxGetApp(), new ExecFuncThreadEvent(func));
    }
}

wxString PhdApp::GetLocalesDir() const
{
    return m_resourcesDir + PATHSEPSTR + _T("locale");
}

// get the imaging date for a given date-time
//    log files started after midnight belong to the prior imaging day
//    imaging day rolls over at 9am
wxDateTime PhdApp::ImagingDay(const wxDateTime& dt)
{
    if (dt.GetHour() >= 9)
        return dt.GetDateOnly();
    // midnight .. 9am belongs to previous day
    static wxDateSpan ONE_DAY(0 /* years */, 0 /* months */, 0 /* weeks */, 1 /* days */);
    return dt.GetDateOnly().Subtract(ONE_DAY);
}

bool PhdApp::IsSameImagingDay(const wxDateTime& a, const wxDateTime& b)
{
    return ImagingDay(a).IsSameDate(ImagingDay(b));
}

void PhdApp::CheckLogRollover()
{
    wxDateTime now = wxDateTime::Now();
    if (IsSameImagingDay(m_logFileTime, now))
        return;

    m_logFileTime = now;
    OpenLogs(true /* rollover */);
}

wxString PhdApp::UserAgent() const
{
    // cppcheck-suppress unknownMacro  // FULLVER / PHD_OSNAME are platform #define string literals
    return _T("phd2/") FULLVER _T(" (") PHD_OSNAME _T(")");
}

void PhdApp::ResetConfiguration()
{
    for (unsigned int i = 0; i < pConfig->NumProfiles(); i++)
        MyFrame::DeleteDarkLibraryFiles(i);

    pConfig->DeleteAll();
}
