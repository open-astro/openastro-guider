/*
 *  camera_reconnect.h
 *  PHD Guiding
 *
 *  Which event a camera auto-reconnect made during a capture ends in (#243, #340). The Alpaca server's word that the
 *  camera is connected again is not enough: the next frame decides. A good frame is EquipmentReconnected, a failed
 *  one EquipmentReconnectFailed. When the capture ends with that failed frame (a single exposure, or a capture being
 *  stopped) the camera stays connected, and EquipmentReconnected is owed to the next good frame. Kept free of wx so it
 *  can be unit tested (tests/capture/test_camera_reconnect.cpp).
 */

#ifndef CAMERA_RECONNECT_H_INCLUDED
#define CAMERA_RECONNECT_H_INCLUDED

#include <string>
#include <utility>

namespace CameraReconnect
{

enum class Report
{
    None,
    Reconnected, // send EquipmentReconnected
    Failed, // send EquipmentReconnectFailed
};

class Verdict
{
public:
    // Another reconnect begins, and sends its own result
    void OnReconnecting() { Clear(); }

    // The reconnect succeeded and capture goes on: the next frame decides
    void OnConnected()
    {
        Clear();
        m_state = State::AwaitingFrame;
    }

    bool AwaitingFrame() const { return m_state == State::AwaitingFrame; }

    Report OnGoodFrame()
    {
        bool const owed = m_state != State::Idle;
        Clear();
        return owed ? Report::Reconnected : Report::None;
    }

    // A calibration or guiding frame failed and is exposed again or dropped (#116, #136): the next frame decides, but a
    // frame has failed since the reconnect, so a stop no longer confirms it
    void OnDroppedFrame(std::string failure)
    {
        if (AwaitingFrame())
            m_droppedFailure = std::move(failure);
    }

    // A frame failed and capture ends. cutShort: by a stop request and not by the camera, which proves nothing, and
    // the server reads the camera as connected, so that confirms the reconnect. staysConnected: the camera is not
    // disconnected for the #104 retry, which would send the EquipmentReconnected otherwise.
    Report OnFailedFrame(bool cutShort, bool staysConnected)
    {
        if (!AwaitingFrame())
            return Report::None;
        if (cutShort && m_droppedFailure.empty())
        {
            Clear();
            return Report::Reconnected;
        }
        m_state = staysConnected ? State::Failed : State::Idle;
        return Report::Failed;
    }

    // Why the last dropped frame failed, empty when none was dropped since the reconnect
    const std::string& DroppedFailure() const { return m_droppedFailure; }

    // The #104 retry sent the EquipmentReconnected, or another camera was selected: nothing is owed
    void Clear()
    {
        m_state = State::Idle;
        m_droppedFailure.clear();
    }

private:
    enum class State
    {
        Idle,
        AwaitingFrame,
        Failed, // reported, the camera still connected: EquipmentReconnected is owed to the next good frame
    };
    State m_state = State::Idle;
    std::string m_droppedFailure;
};

} // namespace CameraReconnect

#endif // CAMERA_RECONNECT_H_INCLUDED
