/*
 *  debuglog.cpp
 *  PHD Guiding
 *
 *  Created by Bret McKee
 *  Copyright (c) 2012 Bret McKee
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
 *    Neither the name of Bret McKee, Dad Dog Development,
 *     Craig Stark, Stark Labs nor the names of its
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

#include "log_limits.h"

#include <chrono>
#if defined(__linux__)
# include <time.h>
#endif
#include <wx/dir.h>
#include <wx/filename.h>

#define ALWAYS_FLUSH_DEBUGLOG
const int RetentionPeriod = 30;

DebugLog::DebugLog()
    : m_enabled(false), m_lastWriteTime(wxDateTime::UNow()), m_lastWriteElapsedMs(ElapsedMs()), m_bytesInFile(0)
{
}

DebugLog::~DebugLog()
{
    wxFFile::Flush();
    wxFFile::Close();
}

static bool ParseLogTimestamp(wxDateTime *p, const wxString& s)
{
    wxDateTime dt;
    wxString::const_iterator iter;
    if (dt.ParseFormat(s, "%Y-%m-%d_%H%M%S", wxDateTime(), &iter) && iter == s.end())
    {
        *p = dt;
        return true;
    }
    return false;
}

wxDateTime DebugLog::GetLogFileTime()
{
    // find the latest log file time
    wxDir dir(Debug.GetLogDir());
    wxString filename;
    // PHD2_DebugLog_YYYY-mm-dd_HHMMSS.txt
    bool cont = dir.GetFirst(&filename, "PHD2_DebugLog_*.txt", wxDIR_FILES);
    wxDateTime latest;
    while (cont)
    {
        wxDateTime dt;
        if (filename.length() == 35 && ParseLogTimestamp(&dt, filename.substr(14, 17)) &&
            (!latest.IsValid() || dt.IsLaterThan(latest)))
        {
            latest = dt;
        }
        cont = dir.GetNext(&filename);
    }

    wxDateTime res = wxDateTime::Now();
    if (latest.IsValid() && PhdApp::IsSameImagingDay(latest, res))
        res = latest;

    return res;
}

bool DebugLog::Enable(bool enable)
{
    bool prevState = m_enabled;

    m_enabled = enable;

    return prevState;
}

// Milliseconds on a clock that nobody sets and that, on Linux, counts a suspend too (CLOCK_BOOTTIME), so a resume
// after a long suspend is not taken for a clock jump (#326)
std::int64_t DebugLog::ElapsedMs()
{
#if defined(__linux__) && defined(CLOCK_BOOTTIME)
    struct timespec ts;
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0)
        return static_cast<std::int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
#endif
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

wxString DebugLog::PathFor(const wxDateTime& fileTime)
{
    // Keep log files separated for multiple PHD2 instances
    wxString qualifier = wxGetApp().GetInstanceNumber() > 1 ? std::to_string(wxGetApp().GetInstanceNumber()) + "_" : "";
    return Debug.GetLogDir() + PATHSEPSTR + _("PHD2_DebugLog_") + qualifier + fileTime.Format(_T("%Y-%m-%d_%H%M%S.txt"));
}

void DebugLog::InitDebugLog(bool enable, bool forceOpen)
{
    const wxDateTime& logFileTime = wxGetApp().GetLogFileTime();

    wxCriticalSectionLocker lock(m_criticalSection);

    if (m_enabled)
    {
        wxFFile::Flush();
        wxFFile::Close();

        m_enabled = false;
    }

    if (enable && (m_path.IsEmpty() || forceOpen))
    {
        m_path = PathFor(logFileTime);

        if (!wxFFile::Open(m_path, "a"))
        {
            // No window to show it in (#115): stderr, which the journal captures under systemd.
            fprintf(stderr, "unable to open debug log file %s\n", static_cast<const char *>(m_path.utf8_str()));
        }
        wxFileOffset length = wxFFile::IsOpened() ? wxFFile::Length() : 0;
        m_bytesInFile = length > 0 ? static_cast<std::uint64_t>(length) : 0;
    }

    m_enabled = enable;
}

bool DebugLog::ChangeDirLog(const wxString& newdir)
{
    bool enabled = IsEnabled();
    bool ok = true;

    if (!SetLogDir(newdir))
    {
        Debug.Write(wxString::Format("Error: unable to set new log dir %s\n", newdir));
        fprintf(stderr, "invalid folder name %s, debug log folder unchanged\n", static_cast<const char *>(newdir.utf8_str()));
        ok = false;
    }

    Debug.Write(wxString::Format("Changed log dir to %s\n", newdir));
    InitDebugLog(enabled, true);

    return ok;
}

// Closes the full file and goes on in a new one named from the time now (#326). Called with the lock held.
bool DebugLog::StartNewFileLocked(const char *reason)
{
    wxString oldPath = m_path;
    wxString newPath = PathFor(wxDateTime::Now());
    if (newPath == oldPath)
        return false; // a second time in the same second: keep writing where we are

    wxFFile::Write(wxString::Format("%s: the log continues in %s\n", reason, newPath));
    wxFFile::Flush();
    wxFFile::Close();

    m_path = newPath;
    m_bytesInFile = 0;
    if (!wxFFile::Open(m_path, "a"))
    {
        fprintf(stderr, "unable to open debug log file %s\n", static_cast<const char *>(m_path.utf8_str()));
        return false;
    }
    wxFileOffset length = wxFFile::Length();
    m_bytesInFile = length > 0 ? static_cast<std::uint64_t>(length) : 0;
    wxString header = wxString::Format("%s: the log continues from %s\n", reason, oldPath);
    wxFFile::Write(header);
    m_bytesInFile += header.length();
    return true;
}

void DebugLog::RemoveOldFiles()
{
    Logger::RemoveMatchingFiles("PHD2_DebugLog*.txt", RetentionPeriod);

    // And the folder's size (#326): the debug and guide logs together, oldest first, never a file still open
    wxArrayString patterns;
    patterns.Add("PHD2_DebugLog*.txt");
    patterns.Add("PHD2_GuideLog*.txt");
    wxArrayString keep;
    {
        wxCriticalSectionLocker lock(m_criticalSection);
        if (!m_path.IsEmpty())
            keep.Add(wxFileName(m_path).GetFullName());
    }
    if (GuideLog.File().IsOpened())
        keep.Add(wxFileName(GuideLog.File().GetName()).GetFullName());
    Logger::CapMatchingFiles(patterns, wxULongLong(LogLimits::kMaxFolderBytes), keep);
}

wxString DebugLog::AddLine(const wxString& str)
{
    return Write(str + "\n");
}

wxString DebugLog::AddBytes(const wxString& str, const unsigned char *pBytes, unsigned int count)
{
    wxString Line = str + " - ";

    for (unsigned int i = 0; i < count; i++)
    {
        unsigned char ch = pBytes[i];
        Line += wxString::Format("%2.2X (%c) ", ch, isprint(ch) ? ch : '?');
    }

    return Write(Line + "\n");
}

bool DebugLog::Flush()
{
    bool ret = true;

    if (m_enabled)
    {
        wxCriticalSectionLocker lock(m_criticalSection);

        ret = wxFFile::Flush();
    }

    return ret;
}

wxString DebugLog::Write(const wxString& str)
{
    if (!m_enabled)
        return str;

    bool startedNewFile = false;
    bool clockJumped = false;
    {
        wxCriticalSectionLocker lock(m_criticalSection);

        wxDateTime now = wxDateTime::UNow();
        wxTimeSpan deltaTime = now - m_lastWriteTime;
        m_lastWriteTime = now;
        std::int64_t elapsedNow = ElapsedMs();
        std::int64_t steadyMs = elapsedNow - m_lastWriteElapsedMs;
        m_lastWriteElapsedMs = elapsedNow;

        // A clock set forward (NTP on a board with no real-time clock, #326): the logs named from the old clock are
        // reopened under the right name by the app's rollover, on the main thread, after this line is written
        clockJumped = LogLimits::ClockJumpedForward(deltaTime.GetMilliseconds().GetValue(), steadyMs);

        if (wxFFile::IsOpened() && LogLimits::FileIsFull(m_bytesInFile))
            startedNewFile = StartNewFileLocked("debug log reached its size cap");

        wxString outputLine = wxString::Format("%s %s %lu %s", now.Format("%H:%M:%S.%l"), deltaTime.Format("%S.%l"),
                                               (unsigned long) wxThread::GetCurrentId(), str);

        wxFFile::Write(outputLine);
        m_bytesInFile += outputLine.length();
#if defined(ALWAYS_FLUSH_DEBUGLOG)
        wxFFile::Flush();
#endif
    }

    if (startedNewFile)
    {
        // Keep the folder under its cap during a long session. On the main thread, where the guide log is opened and
        // closed, so its open file is read safely
        wxGetApp().CallAfter([]() { Debug.RemoveOldFiles(); });
    }
    if (clockJumped)
    {
        Write("the clock jumped forward: reopening the logs under the time now\n");
        wxGetApp().CallAfter([]() { wxGetApp().CheckLogRollover(); });
    }

    return str;
}

DebugLog& operator<<(DebugLog& out, const wxString& str)
{
    out.Write(str);
    return out;
}

DebugLog& operator<<(DebugLog& out, const char *str)
{
    out.Write(str);
    return out;
}

DebugLog& operator<<(DebugLog& out, const int i)
{
    out.Write(wxString::Format(_T("%d"), i));
    return out;
}

DebugLog& operator<<(DebugLog& out, const double d)
{
    out.Write(wxString::Format(_T("%f"), d));
    return out;
}
