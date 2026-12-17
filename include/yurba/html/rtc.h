#ifndef YURBA_HTML_RTC_H
#define YURBA_HTML_RTC_H

// WebRTC peer connections behind an interface, so the script engine needs no WebRTC library to build. Arguments and
// results that have many fields (configurations, descriptions, transceiver lists, parameters, statistics) travel as
// JSON text in the shapes the W3C dictionaries have; the hot paths (data channel messages, tracks) are typed.

#include <cstdint>
#include <memory>
#include <string>

#include "media.h"

namespace yurba::html
{
    // What a peer connection reports. Called on the engine's threads: the receiver queues it for the page's thread.
    struct rtc_event
    {
        // "done": an operation finished (op; json has "ok" and on failure "error":{"name","message"}, plus the result)
        // "state": signalling, gathering, ICE or connection state changed (json: the whole state, as query("state") gives it)
        // "candidate": json {"candidate","sdpMid","sdpMLineIndex","usernameFragment","url"}; empty candidate = gathering
        //   ended for the generation
        // "candidateerror": json {"address","port","url","errorCode","errorText"}
        // "negotiationneeded": number = the event id to check with rtc_peer::negotiation_still_needed
        // "track": a remote track arrived: json {"transceiver","streams":[ids]} (state() has the rest)
        // "removetrack": json {"transceiver"}
        // "unmute": json {"transceiver"}: a remote track's media started flowing
        // "datachannel": a remote peer opened a channel: channel, json = its properties (see rtc_peer::open_channel)
        // "dcstate": channel, json {"readyState","id"}
        // "dcmessage": channel, data, binary
        // "dcbuffered": channel, number = the new buffered amount (sent when it falls)
        // "dcerror": channel, json {"name","message","errorDetail","sctpCauseCode"}
        // "frame": an encoded frame of a transformed sender (op 1) or receiver (op 0): channel = the transceiver,
        //   number = the frame's id for write_frame, data = its payload (binary), json {"sender","kind","type",
        //   "timestamp","metadata"}; metadata times are "captureTimeAgo"/"receiveTimeAgo", milliseconds before the event
        std::string                     type;
        int                             op      = 0;
        int                             channel = 0;
        double                          number  = 0;
        bool                            binary  = false;
        std::string                     json;
        std::string                     data;
    };

    class rtc_observer
    {
      public:
        virtual ~rtc_observer()                    = default;
        virtual void rtc_notify(rtc_event&& event) = 0;
    };

    // One RTCPeerConnection. Methods are called on the page's thread and return quickly.
    class rtc_peer
    {
      public:
        virtual ~rtc_peer() = default;

        // Asynchronous operations: createOffer, createAnswer, setLocalDescription, setRemoteDescription,
        // addIceCandidate, getStats, setParameters. json holds the arguments; a "done" event with the same op answers.
        virtual void call(int op, const std::string& method, const std::string& json) = 0;
        // Synchronous ones: state, getParameters, setDirection, stop, setCodecPreferences, restartIce, removeTrack,
        // setConfiguration, transform ({"transceiver","sender","on"}: encoded frames to the page as "frame" events, or
        // straight on), keyFrame, ... Returns JSON: the result, or {"error":{"name","message"}}.
        virtual std::string query(const std::string& method, const std::string& json) = 0;
        // addTrack, addTransceiver, replaceTrack with a local track: source is the track's capture source (null for
        // none); synchronous like query
        virtual std::string track_call(const std::string& method, const std::string& json, std::shared_ptr<capture_source> source) = 0;
        // the remote track of a transceiver's receiver as a capture source (made on first use)
        virtual std::shared_ptr<capture_source> receiver_source(int transceiver) = 0;
        virtual bool negotiation_still_needed(uint32_t event_id) = 0;
        // the page's answer for a "frame" event: the frame goes on with this payload. A frame never written back is
        // dropped, as in Chrome.
        virtual void write_frame(int transceiver, bool sender, double frame, const std::string& data) = 0;
        // createDataChannel: json {"label","ordered","maxPacketLifeTime","maxRetransmits","protocol","negotiated","id",
        // "priority"}; returns the channel's handle (> 0) and fills json_out with its properties, or 0 and json_out
        // = {"error":{"name","message"}}
        virtual int  open_channel(const std::string& json, std::string& json_out) = 0;
        // false: the channel's send queue is full (the caller closes it, as Chrome does)
        virtual bool send(int channel, const std::string& data, bool binary) = 0;
        virtual void close_channel(int channel) = 0;
        // stops everything; no events come after it
        virtual void close() = 0;
    };

    class rtc_engine
    {
      public:
        virtual ~rtc_engine() = default;
        // json: the RTCConfiguration, already checked by the caller, plus "exposeAddresses": true when the page may
        // see the machine's addresses (it has camera or microphone permission) instead of mDNS names
        virtual std::shared_ptr<rtc_peer> create_peer(const std::string& json, std::shared_ptr<rtc_observer> observer,
                                                      std::string& error_name, std::string& error_message) = 0;
        // RTCRtpSender/RTCRtpReceiver.getCapabilities(kind) as JSON, "null" for an unknown kind
        virtual std::string capabilities(const std::string& kind, bool sender) = 0;
        // RTCPeerConnection.generateCertificate: json {"name","namedCurve"|"modulusLength","expires"}; returns
        // {"id","expires","fingerprints":[{"algorithm","value"}]} or {"error":...}; ids go in "certificates"
        virtual std::string generate_certificate(const std::string& json) = 0;
    };
} // namespace yurba::html

#endif // YURBA_HTML_RTC_H
