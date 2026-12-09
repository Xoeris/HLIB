#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace HLIB::Imaging {

enum class TrackKind : uint8_t {
    Video = 0,
    Audio = 1,
    Text = 2,
    Effect = 3,
    Adjustment = 4,
};

enum class EasingKind : uint8_t {
    Linear = 0,
    EaseIn = 1,
    EaseOut = 2,
    EaseInOut = 3,
    Bezier = 4,
};

enum class BlendMode : uint8_t {
    Normal = 0,
    Add = 1,
    Multiply = 2,
    Screen = 3,
    Overlay = 4,
};

struct Keyframe {
    double timeSec = 0.0;
    float value = 0.0f;
    EasingKind easing = EasingKind::EaseInOut;
    float cx1 = 0.42f;
    float cy1 = 0.0f;
    float cx2 = 0.58f;
    float cy2 = 1.0f;
};

struct PropertyTrack {
    std::string property;
    std::vector<Keyframe> keyframes;
};

struct ColorGrade {
    float exposure = 0.0f;      // -2.0 .. +2.0 stops
    float contrast = 1.0f;      // 0.2 .. 2.0
    float saturation = 1.0f;    // 0.0 .. 2.0
    float temperature = 0.0f;   // -1.0 .. +1.0
    float liftR = 0.0f, liftG = 0.0f, liftB = 0.0f;
    float gammaR = 1.0f, gammaG = 1.0f, gammaB = 1.0f;
    float gainR = 1.0f, gainG = 1.0f, gainB = 1.0f;
    float vignette = 0.0f;      // 0.0 .. 1.0
};

struct Clip {
    int32_t id = 0;
    std::string name;
    std::string sourceUri;
    double startSec = 0.0;
    double durationSec = 4.0;
    double trimInSec = 0.0;
    float speed = 1.0f;
    float opacity = 1.0f;
    float posX = 0.0f;
    float posY = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotationDeg = 0.0f;
    float volume = 1.0f;
    uint32_t accentRgba = 0xFF38BDF8u;
    BlendMode blend = BlendMode::Normal;
    ColorGrade grade;
    std::vector<PropertyTrack> animations;
};

struct Track {
    int32_t id = 0;
    std::string name;
    TrackKind kind = TrackKind::Video;
    bool muted = false;
    bool locked = false;
    bool visible = true;
    std::vector<Clip> clips;
};

class Composition {
public:
    Composition(int32_t width = 1920, int32_t height = 1080, double fps = 60.0);

    int32_t Width() const { return m_width; }
    int32_t Height() const { return m_height; }
    double Fps() const { return m_fps; }
    double DurationSec() const;

    void SetResolution(int32_t width, int32_t height, double fps);

    int32_t AddTrack(std::string_view name, TrackKind kind);
    int32_t AddClip(int32_t trackId, std::string_view name, std::string_view sourceUri,
                    double startSec, double durationSec, uint32_t accentRgba = 0xFF38BDF8u);

    // Splits clip at timeline timeSec into left and right clips; returns new right clip id or 0.
    int32_t SplitClip(int32_t trackId, int32_t clipId, double timeSec);

    bool SetKeyframe(int32_t trackId, int32_t clipId, std::string_view property, const Keyframe& kf);
    float EvaluateProperty(int32_t trackId, int32_t clipId, std::string_view property, double timeSec, float fallback) const;

    bool SetClipGrade(int32_t trackId, int32_t clipId, const ColorGrade& grade);
    bool SetTrackMuted(int32_t trackId, bool muted);

    const std::vector<Track>& Tracks() const { return m_tracks; }
    Track* FindTrack(int32_t trackId);
    const Track* FindTrack(int32_t trackId) const;
    Clip* FindClip(int32_t trackId, int32_t clipId);
    const Clip* FindClip(int32_t trackId, int32_t clipId) const;

    std::string ExportJson() const;

private:
    int32_t m_width = 1920;
    int32_t m_height = 1080;
    double m_fps = 60.0;
    int32_t m_nextTrackId = 1;
    int32_t m_nextClipId = 1;
    std::vector<Track> m_tracks;
};

// Renders a preview RGBA8 frame (width * height * 4 bytes) of the composition at timeSec.
void RenderPreviewFrame(const Composition& comp, double timeSec, int32_t outWidth, int32_t outHeight, uint8_t* outRgba);

}  // namespace HLIB::Imaging
