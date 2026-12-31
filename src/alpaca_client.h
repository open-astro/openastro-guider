/*
 *  alpaca_client.h
 *  PHD Guiding
 *
 *  Copyright (c) 2026 PHD2 Developers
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

#ifndef ALPACA_CLIENT_H
#define ALPACA_CLIENT_H

#include "phd.h"
#include "alpaca_errors.h"
#include "alpaca_request_limits.h"
#include "json_parser.h"
#include <curl/curl.h>
#include <atomic>
#include <wx/thread.h>
#include <sstream>

class AlpacaClient
{
private:
    CURL *m_curl;
    wxString m_host;
    long m_port;
    long m_deviceNumber;
    long m_clientId;
    std::atomic<long> m_clientTransactionId;
    std::stringstream m_response;
    wxMutex m_mutex;
    bool m_logRequests = true;
    bool m_logNotConnected = true;
    static thread_local bool t_quietRequests; // QuietRequests
    int m_getAttempts = 3;
    long m_timeoutMs = 30000; // the whole request's curl timeout (SetTimeoutMs); AlpacaRequestLimits restores it

    static size_t WriteCallback(void *contents, size_t size, size_t nmemb, void *userp);
    wxString BuildRequestUrl(const wxString& endpoint) const;
    long NextClientTransactionId();
    wxString AppendClientInfo(const wxString& url, const wxString& params);
    std::string BuildPutBody(const wxString& params);

public:
    AlpacaClient(const wxString& host, long port, long deviceNumber);
    ~AlpacaClient();

    // callError (optional, #97): on failure, which layer failed (transport, HTTP status, parse, Alpaca
    // error) and its text; Kind::None on success. Every failure return fills it (AlpacaErrors::CallErrorScope).
    bool Get(const wxString& endpoint, JsonParser& parser, long *errorCode = nullptr, std::string *rawResponse = nullptr,
             wxString *errorMessage = nullptr, AlpacaErrors::CallError *callError = nullptr);
    bool GetRaw(const wxString& endpoint, const wxString& acceptHeader, std::string *response, std::string *contentType,
                long *errorCode = nullptr, AlpacaErrors::CallError *callError = nullptr);
    bool Put(const wxString& endpoint, const wxString& params, JsonParser& parser, long *errorCode = nullptr,
             wxString *errorMessage = nullptr, AlpacaErrors::CallError *callError = nullptr);
    bool GetDouble(const wxString& endpoint, double *value, long *errorCode = nullptr);
    bool GetInt(const wxString& endpoint, int *value, long *errorCode = nullptr);
    bool GetBool(const wxString& endpoint, bool *value, long *errorCode = nullptr, wxString *errorMessage = nullptr,
                 AlpacaErrors::CallError *callError = nullptr);
    bool GetString(const wxString& endpoint, wxString *value, long *errorCode = nullptr);
    // limits (optional, #294): this request's own timeout and abort check (alpaca_request_limits.h). A
    // request the abort check gave up fails as Transport with curlCode kCurlAbortedByCallback.
    bool PutAction(const wxString& endpoint, const wxString& action, const wxString& params, long *errorCode = nullptr,
                   wxString *errorMessage = nullptr, AlpacaErrors::CallError *callError = nullptr,
                   const AlpacaRequestLimits *limits = nullptr);

    wxString GetBaseUrl() const;

    // For background readers: a shorter curl timeout than the 30 s default,
    // and no debug log lines for successful GETs (failures are still logged).
    void SetTimeoutMs(long totalMs, long connectMs);
    void SetLogRequests(bool log);
    // false: a GET answered with NotConnected (0x407) is not logged; the caller logs the change instead (#341)
    void SetLogNotConnected(bool log);
    // GET attempts when the server drops the connection (default 3)
    void SetGetAttempts(int attempts);

    // While one is alive, the GETs made on its thread write no request line, on every client (#326):
    // a poll loop writes one summary line instead. Failures are still logged.
    class QuietRequests
    {
        bool m_prev;

    public:
        QuietRequests();
        ~QuietRequests();
        QuietRequests(const QuietRequests&) = delete;
        QuietRequests& operator=(const QuietRequests&) = delete;
    };
};

#endif // ALPACA_CLIENT_H
