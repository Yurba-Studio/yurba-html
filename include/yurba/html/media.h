#ifndef YURBA_HTML_MEDIA_H
#define YURBA_HTML_MEDIA_H

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace yurba::html
{
    // The player calls these from its own threads.
    class media_resource
    {
      public:
        virtual ~media_resource() = default;
        // blocks; returns the byte count (may be short), 0 at EOF, -1 on error or after close()
        virtual int64_t read(uint64_t offset, void* buf, size_t len) = 0;
        // -1 if unknown
        virtual int64_t size() = 0;
        virtual std::string content_type() = 0;
        // pending and later reads return -1
        virtual void close() = 0;
    };

    // 1..22 must match MF_MEDIA_ENGINE_EVENT
    enum media_event_code
    {
        media_ev_loadstart = 1,
        media_ev_progress,
        media_ev_suspend,
        media_ev_abort,
        media_ev_error,
        media_ev_emptied,
        media_ev_stalled,
        media_ev_play,
        media_ev_pause,
        media_ev_loadedmetadata,
        media_ev_loadeddata,
        media_ev_waiting,
        media_ev_playing,
        media_ev_canplay,
        media_ev_canplaythrough,
        media_ev_seeking,
        media_ev_seeked,
        media_ev_timeupdate,
        media_ev_ended,
        media_ev_ratechange,
        media_ev_durationchange,
        media_ev_volumechange,
        media_ev_format_change = 30, // video size may have changed (resize)
        media_ev_frame_ready   = 31, // first frame can be drawn
        media_ev_source_open = 40,
        media_ev_source_ended,
        media_ev_source_close,
        // source buffer events; sb is the buffer id
        media_ev_update_start = 50,
        media_ev_update,
        media_ev_update_end,
        media_ev_update_error, // value is the player's HRESULT
        media_ev_update_abort,
    };

    // Called from any thread; the engine queues events for its own thread.
    class media_client
    {
      public:
        virtual ~media_client()                                   = default;
        virtual void media_event(int event, int sb, double value) = 0;
    };

    struct media_time_range
    {
        double start = 0;
        double end   = 0;
    };

    struct media_status
    {
        double current_time  = 0;
        double duration      = NAN;
        bool   paused        = true;
        bool   ended         = false;
        bool   seeking       = false;
        int    ready_state   = 0; // HAVE_NOTHING .. HAVE_ENOUGH_DATA
        int    network_state = 0; // NETWORK_EMPTY .. NETWORK_NO_SOURCE
        int    error         = 0; // MediaError code, 0 if none
        bool   muted         = false;
        double volume        = 1;
        int    video_width   = 0;
        int    video_height  = 0;
        std::vector<media_time_range> buffered;
        std::vector<media_time_range> seekable;
    };

    // All calls come from the document's thread.
    class media_player
    {
      public:
        virtual ~media_player() = default;

        virtual void load(std::shared_ptr<media_resource> resource, const std::string& url) = 0;
        // source buffers can be added after the source_open event
        virtual bool attach_source()                                                 = 0;
        virtual void unload()                                                        = 0;
        virtual void play()                                                          = 0;
        virtual void pause()                                                         = 0;
        // fast: to the nearest key frame
        virtual void seek(double time, bool fast)                                    = 0;
        virtual void set_volume(double volume)                                       = 0;
        virtual void set_muted(bool muted)                                           = 0;
        virtual void set_rate(double rate)                                           = 0;
        virtual void set_loop(bool loop)                                             = 0;
        virtual void set_preload(int preload) { (void) preload; } // 0 none, 1 metadata, 2 auto
        // tab-level mute, separate from the page's muted; true if the output changed
        virtual bool set_output_muted(bool muted)
        {
            (void) muted;
            return false;
        }
        virtual bool audible() { return false; }
        // reroutes the sound to Web Audio, so the player goes silent; nullptr if unsupported
        virtual std::shared_ptr<class audio_capture_reader> audio_tap() { return nullptr; }
        virtual media_status status()                                                = 0;
        // true: repaint the element
        virtual bool next_frame()                                                    = 0;
        virtual bool has_frame() const                                               = 0;
        // A player paused for a while may release its decoder, keeping the last frame. Anything that needs the decoder
        // again (play, seek, new source) restores it without page-visible events. Returns true if released.
        virtual bool suspend() { return false; }
        // Same for a silent player in a hidden tab, like Chrome pausing muted hidden videos: the page still sees it
        // playing (its time stops). resume_playing or any call needing the decoder restores it. Returns true if released.
        virtual bool suspend_playing() { return false; }
        virtual void resume_playing() {}

        // -1 with error set to a DOMException name
        virtual int  add_source_buffer(const std::string& type, std::string& error)           = 0;
        virtual void remove_source_buffer(int sb)                                             = 0;
        // the data is kept until the buffer's update_end event
        virtual bool append(int sb, std::string&& data)                                       = 0;
        virtual bool remove(int sb, double start, double end)                                 = 0;
        virtual void abort(int sb)                                                            = 0;
        virtual void set_timestamp_offset(int sb, double offset)                              = 0;
        virtual void set_append_window(int sb, double start, double end)                      = 0;
        virtual void set_sequence_mode(int sb, bool sequence)                                 = 0;
        virtual std::vector<media_time_range> buffered(int sb)                                = 0;
        virtual void set_duration(double duration)                                            = 0;
        // error: 0 none, 1 network, 2 decode
        virtual void end_of_stream(int error)                                                 = 0;
        // MediaSource.readyState: 1 closed, 2 open, 3 ended
        virtual int  source_state()                                                           = 0;
    };

    // called on the device's thread
    class audio_render
    {
      public:
        virtual ~audio_render() = default;
        // interleaved
        virtual void render(float* out, int frames, int channels) = 0;
    };
    class audio_device
    {
      public:
        virtual ~audio_device()               = default;
        virtual int    sample_rate() const    = 0;
        virtual int    channels() const       = 0;
        virtual double latency() const        = 0; // seconds
        // the destructor stops the device
        virtual void   start(std::shared_ptr<audio_render> renderer) = 0;
    };

    // Tracks and players share a capture source; the device closes when the last holder releases it.
    enum capture_kind
    {
        capture_video        = 0, // videoinput
        capture_audio        = 1, // audioinput
        capture_audio_output = 2, // audiooutput, listed only
        capture_display      = 3, // getDisplayMedia; ids "screen:N:0", "window:HWND:0"
        capture_display_audio = 4, // system sound for getDisplayMedia; id "loopback"
    };

    struct capture_device
    {
        int         kind = capture_video;
        std::string id;    // container's device name, never exposed to pages as is
        std::string label;
        std::string group; // physical device, e.g. a camera and its microphone
        bool        is_default = false;
    };

    // empty and zero mean defaults
    struct capture_request
    {
        int         kind = capture_video;
        std::string device_id;
        int         width      = 0;
        int         height     = 0;
        double      frame_rate = 0;
    };

    struct capture_settings
    {
        std::string device_id;
        std::string label;
        std::string group;
        int         width       = 0;
        int         height      = 0;
        double      frame_rate  = 0;
        int         sample_rate = 0;
        int         channels    = 0;
        std::string display_surface; // "monitor" or "window" for display sources
    };

    // a camera control (MediaStreamTrack getCapabilities/getSettings); step 0: the camera has none
    struct capture_control
    {
        double min = 0, max = 0, step = 0, value = 0;
    };

    struct capture_capabilities
    {
        int             min_width = 0, max_width = 0, min_height = 0, max_height = 0;
        double          max_frame_rate = 0;
        // with "manual" and "continuous" exposure and focus modes
        capture_control exposure_time, focus_distance;
        // ImageCapture's largest photo; 0: the largest video size
        int             max_photo_width = 0, max_photo_height = 0;
    };

    // top-down BGRA; seq 0: no frame yet
    struct capture_frame
    {
        int                                         width  = 0;
        int                                         height = 0;
        std::shared_ptr<const std::vector<uint8_t>> pixels;
        uint64_t                                    seq = 0;
    };

    // Interleaved floats at the device rate; keeps only the newest second unread.
    class audio_capture_reader
    {
      public:
        virtual ~audio_capture_reader()   = default;
        virtual int    sample_rate() const = 0;
        virtual int    channels() const    = 0;
        virtual int    read(float* out, int frames) = 0;
        virtual size_t available() const   = 0;
        // live sources drop old audio for slow consumers
        virtual bool   live() const { return true; }
    };

    class capture_source
    {
      public:
        virtual ~capture_source() = default;
        virtual int              kind() const     = 0;
        virtual capture_settings settings() const = 0;
        virtual capture_capabilities capabilities() const { return {}; }
        virtual bool             ended() const    = 0;
        virtual capture_frame    frame() const { return {}; }
        virtual std::shared_ptr<audio_capture_reader> audio_reader() { return nullptr; }
        // peak over the last ~100 ms, 0..1
        virtual float            level() const { return 0; }
    };

    // Fragmented MP4; called on any thread.
    class recorder_client
    {
      public:
        virtual ~recorder_client() = default;
        virtual void recorder_data(std::string&& bytes) = 0;
        // error is empty on a normal stop
        virtual void recorder_end(const std::string& error) = 0;
    };

    struct recorder_options
    {
        std::string mime_type;          // "video/mp4", "audio/mp4"
        uint32_t    video_bits = 2500000;
        uint32_t    audio_bits = 128000;
    };

    class media_recorder
    {
      public:
        virtual ~media_recorder() = default;
        virtual bool start()   = 0;
        virtual void flush()   = 0;
        virtual void pause()   = 0;
        virtual void resume()  = 0;
        // finishes the file, then calls recorder_end
        virtual void stop()    = 0;
    };

    // WebCodecs. Pictures are top-down premultiplied BGRA, like capture frames and canvases.
    struct video_picture
    {
        int                                         width  = 0;
        int                                         height = 0;
        std::shared_ptr<const std::vector<uint8_t>> pixels;
        int64_t                                     timestamp = 0; // microseconds
    };

    struct video_chunk
    {
        std::string data;          // Annex B for H.264
        int64_t     timestamp = 0; // microseconds
        bool        key       = false;
    };

    struct video_codec_config
    {
        std::string codec;           // "vp8", "vp09.*", "avc1.PPCCLL"
        int         width     = 0;   // encoders only
        int         height    = 0;
        uint32_t    bitrate   = 0;   // bits per second, 0 = codec default
        double      framerate = 0;
        bool        realtime  = false;
    };

    // Called from one thread at a time and may block: the engine runs each codec on its own thread.
    class video_encoder
    {
      public:
        virtual ~video_encoder() = default;
        // pictures of another size are scaled to the configured one
        virtual bool encode(const video_picture& picture, bool key, std::vector<video_chunk>& out, std::string& error) = 0;
        virtual bool flush(std::vector<video_chunk>& out, std::string& error)                                          = 0;
    };

    class video_decoder
    {
      public:
        virtual ~video_decoder() = default;
        virtual bool decode(const video_chunk& chunk, std::vector<video_picture>& out, std::string& error) = 0;
        virtual bool flush(std::vector<video_picture>& out, std::string& error)                          = 0;
    };

    // Any thread.
    class video_codecs
    {
      public:
        virtual ~video_codecs() = default;
        virtual bool supported(const video_codec_config& config, bool encoder) = 0;
        virtual std::unique_ptr<video_encoder> create_encoder(const video_codec_config& config, std::string& error) = 0;
        virtual std::unique_ptr<video_decoder> create_decoder(const video_codec_config& config, std::string& error) = 0;
    };

    struct speech_voice
    {
        std::string uri, name, lang;
        bool        is_default = false;
    };
    struct speech_request
    {
        int         id = 0;
        std::string text, voice_uri, lang;
        double      rate = 1, pitch = 1, volume = 1;
    };
    // Any thread. "boundary" gives the word's UTF-16 offset and length; "canceled" means never spoken.
    class speech_client
    {
      public:
        virtual ~speech_client() = default;
        virtual void speech_event(int id, const char* type, int char_index, int char_length) = 0;
    };
    class speech_synth
    {
      public:
        virtual ~speech_synth() = default;
        virtual std::vector<speech_voice> voices() = 0;
        virtual void speak(const speech_request& request) = 0;
        virtual void cancel() = 0;
        virtual void pause()  = 0;
        virtual void resume() = 0;
    };
} // namespace yurba::html

#endif // YURBA_HTML_MEDIA_H
