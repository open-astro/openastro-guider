/*
 *  rotator_alpaca.cpp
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

#include "phd.h"

#ifdef ROTATOR_ALPACA

# include "rotator_alpaca.h"
# include "alpaca_client.h"
# include "connect_retry.h"

static const int kConnectTimeoutMs = 10000;
static const int kConnectPollIntervalMs = 100;

RotatorAlpaca::RotatorAlpaca() : m_client(nullptr), m_host(pConfig->Profile.GetString("/alpaca/host", _T("localhost")))
{
    m_port = pConfig->Profile.GetLong("/alpaca/port", 0);
    m_deviceNumber = pConfig->Profile.GetLong("/alpaca/rotator_device", 0);
    m_Name = wxString::Format("Alpaca Rotator [%s:%ld/%ld]", m_host, m_port, m_deviceNumber);
}

RotatorAlpaca::~RotatorAlpaca()
{
    Disconnect();
    if (m_client)
    {
        delete m_client;
        m_client = nullptr;
    }
}

bool RotatorAlpaca::WaitForConnected()
{
    if (!m_client)
    {
        return false;
    }

    wxString endpoint = wxString::Format("rotator/%ld/connected", m_deviceNumber);
    bool connected = false;
    long errorCode = 0;
    int attempts = kConnectTimeoutMs / kConnectPollIntervalMs;
    if (attempts < 1)
    {
        attempts = 1;
    }

    Debug.Write(
        wxString::Format("Alpaca Rotator: waiting up to %d ms for device %ld to connect\n", kConnectTimeoutMs, m_deviceNumber));
    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        if (m_client->GetBool(endpoint, &connected, &errorCode) && connected)
        {
            return true;
        }
        wxMilliSleep(kConnectPollIntervalMs);
    }

    return false;
}

// A failed connect's Alert; the background retry (#104) logs it instead of raising one at every attempt
static void ConnectFailedAlert(const wxString& msg)
{
    if (ConnectRetry::QuietConnect())
        Debug.Write("rotator connect failed (background retry, no alert): " + msg + "\n");
    else if (pFrame)
        pFrame->Alert(msg);
}

bool RotatorAlpaca::Connect()
{
    if (IsConnected())
    {
        Debug.Write("Alpaca Rotator: attempt to connect when already connected\n");
        return false;
    }

    // If not configured, reload the profile settings in case they were set
    // over the API since this rotator object was created. Never open the
    // setup dialog from Connect(): connects arrive over JSON-RPC on the
    // headless daemon, where a modal dialog would hang the main loop.
    if (m_port == 0)
    {
        m_host = pConfig->Profile.GetString("/alpaca/host", _T("localhost"));
        m_port = pConfig->Profile.GetLong("/alpaca/port", 0);
        m_deviceNumber = pConfig->Profile.GetLong("/alpaca/rotator_device", 0);
        if (m_port == 0)
        {
            Debug.Write("Alpaca Rotator: not configured, skipping connection\n");
            ConnectRetry::RecordConnectError(GearDevice::Rotator, ConnectRetry::kNotConfiguredReason, false);
            ConnectFailedAlert(_("Alpaca Rotator is not configured - set the Alpaca server host and port first"));
            return true;
        }
    }

    Debug.Write(wxString::Format("Alpaca Rotator connecting to %s:%ld device %ld\n", m_host, m_port, m_deviceNumber));

    if (!m_client)
    {
        m_client = new AlpacaClient(m_host, m_port, m_deviceNumber);
    }

    wxString endpoint = wxString::Format("rotator/%ld/connected", m_deviceNumber);
    bool connected = false;
    long errorCode = 0;
    AlpacaErrors::CallError callError;
    if (!m_client->GetBool(endpoint, &connected, &errorCode, nullptr, &callError))
    {
        // the one-line reason for the caller of the connect (#104)
        ConnectRetry::RecordConnectError(GearDevice::Rotator, AlpacaErrors::CallErrorReason(callError));
        wxString msg = wxString::Format(_("Alpaca Rotator: Failed to query connection status (error %ld)"), errorCode);
        Debug.Write(msg + "\n");
        ConnectFailedAlert(msg);
        return true;
    }

    if (!connected)
    {
        wxString params = "Connected=true";
        JsonParser parser;
        // Put leaves errorCode alone when no response came: don't report the GET's 200 for it
        errorCode = 0;
        if (!m_client->Put(endpoint, params, parser, &errorCode, nullptr, &callError))
        {
            std::string reason = AlpacaErrors::CallErrorReason(callError);
            ConnectRetry::RecordConnectError(GearDevice::Rotator, reason);
            wxString msg =
                wxString::Format(_("Alpaca Rotator: Failed to connect device %ld (error %ld)"), m_deviceNumber, errorCode);
            if (!reason.empty())
                msg += ": " + wxString(reason.c_str(), wxConvUTF8);
            Debug.Write(msg + "\n");
            ConnectFailedAlert(msg);
            return true;
        }

        if (!WaitForConnected())
        {
            ConnectRetry::RecordConnectError(GearDevice::Rotator,
                                             "the rotator did not report connected after the "
                                             "Connected=true request");
            wxString msg = wxString::Format(_("Alpaca Rotator: Timed out waiting for device %ld to connect"), m_deviceNumber);
            Debug.Write(msg + "\n");
            ConnectFailedAlert(msg);
            return true;
        }
    }

    wxString name;
    endpoint = wxString::Format("rotator/%ld/name", m_deviceNumber);
    if (m_client->GetString(endpoint, &name, &errorCode) && !name.IsEmpty())
    {
        m_Name = wxString::Format("Alpaca Rotator [%s:%ld/%ld] - %s", m_host, m_port, m_deviceNumber, name);
    }
    else
    {
        m_Name = wxString::Format("Alpaca Rotator [%s:%ld/%ld]", m_host, m_port, m_deviceNumber);
    }

    Debug.Write(wxString::Format("Alpaca Rotator: Connected to %s\n", m_Name));
    Rotator::Connect();

    return false;
}

bool RotatorAlpaca::Disconnect()
{
    if (!IsConnected())
    {
        Debug.Write("Alpaca Rotator: attempt to disconnect when not connected\n");
        return false;
    }

    if (m_client)
    {
        wxString endpoint = wxString::Format("rotator/%ld/connected", m_deviceNumber);
        wxString params = "Connected=false";
        long errorCode = 0;
        JsonParser parser;
        m_client->Put(endpoint, params, parser, &errorCode);
    }

    Rotator::Disconnect();
    Debug.Write("Alpaca Rotator: Disconnected\n");
    return false;
}

wxString RotatorAlpaca::Name() const
{
    return m_Name;
}

namespace
{

class AlpacaRotatorProperties : public RotatorProperties
{
    AlpacaClient& m_client;
    long m_deviceNumber;

    wxString Endpoint(const char *property) const { return wxString::Format("rotator/%ld/%s", m_deviceNumber, property); }

    static bool Checked(bool ok, const char *property, long errorCode)
    {
        if (!ok)
            Debug.Write(wxString::Format("Alpaca Rotator: Failed to get %s (error %ld)\n", property, errorCode));
        return ok;
    }

public:
    AlpacaRotatorProperties(AlpacaClient& client, long deviceNumber) : m_client(client), m_deviceNumber(deviceNumber) { }

    bool GetDouble(const char *property, double *value, long *errorCode) override
    {
        bool ok = m_client.GetDouble(Endpoint(property), value, errorCode);
        return Checked(ok, property, *errorCode);
    }

    bool GetBool(const char *property, bool *value, long *errorCode) override
    {
        bool ok = m_client.GetBool(Endpoint(property), value, errorCode);
        return Checked(ok, property, *errorCode);
    }

    bool GetInt(const char *property, int *value, long *errorCode) override
    {
        bool ok = m_client.GetInt(Endpoint(property), value, errorCode);
        return Checked(ok, property, *errorCode);
    }
};

} // namespace

RotatorAngle RotatorAlpaca::Position() const
{
    if (!IsConnected() || !m_client)
    {
        return RotatorAngle();
    }

    AlpacaRotatorProperties properties(*m_client, m_deviceNumber);
    return ReadRotatorAngle(properties);
}

Rotator *AlpacaRotatorFactory::MakeAlpacaRotator()
{
    return new RotatorAlpaca();
}

#endif // ROTATOR_ALPACA
