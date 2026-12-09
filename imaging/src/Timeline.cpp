#include "HLIB/Imaging/Timeline.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace HLIB::Imaging {

namespace {

float EvalEasing(float u, const Keyframe& k0) {
    u = std::clamp(u, 0.0f, 1.0f);
    switch (k0.easing) {
        case EasingKind::Linear: return u;
        case EasingKind::EaseIn: return u * u * u;
        case EasingKind::EaseOut: {
            float q = 1.0f - u;
            return 1.0f - q * q * q;
        }
        case EasingKind::EaseInOut:
            return u < 0.5f ? 4.0f * u * u * u : 1.0f - std::pow(-2.0f * u + 2.0f, 3.0f) * 0.5f;
        case EasingKind::Bezier: {
            // Cubic Bezier approximation with P0=(0,0), P1=(cx1,cy1), P2=(cx2,cy2), P3=(1,1)
            float inv = 1.0f - u;
            return 3.0f * inv * inv * u * k0.cy1 + 3.0f * inv * u * u * k0.cy2 + u * u * u;
        }
        default: return u;
    }
}

std::string EscapeJson(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

}  // namespace

Composition::Composition(int32_t width, int32_t height, double fps)
    : m_width(width > 0 ? width : 1920),
      m_height(height > 0 ? height : 1080),
      m_fps(fps > 0.0 ? fps : 60.0) {}

void Composition::SetResolution(int32_t width, int32_t height, double fps) {
    if (width > 0) m_width = width;
    if (height > 0) m_height = height;
    if (fps > 0.0) m_fps = fps;
}

double Composition::DurationSec() const {
    double maxEnd = 0.0;
    for (const auto& tr : m_tracks) {
        for (const auto& cl : tr.clips) {
            maxEnd = std::max(maxEnd, cl.startSec + cl.durationSec);
        }
    }
    return maxEnd;
}

int32_t Composition::AddTrack(std::string_view name, TrackKind kind) {
    Track tr;
    tr.id = m_nextTrackId++;
    tr.name = std::string(name);
    tr.kind = kind;
    m_tracks.push_back(std::move(tr));
    return m_tracks.back().id;
}

int32_t Composition::AddClip(int32_t trackId, std::string_view name, std::string_view sourceUri,
                             double startSec, double durationSec, uint32_t accentRgba) {
    Track* tr = FindTrack(trackId);
    if (!tr || durationSec <= 0.0) return 0;
    Clip cl;
    cl.id = m_nextClipId++;
    cl.name = std::string(name);
    cl.sourceUri = std::string(sourceUri);
    cl.startSec = std::max(0.0, startSec);
    cl.durationSec = durationSec;
    cl.accentRgba = accentRgba;
    tr->clips.push_back(std::move(cl));
    std::sort(tr->clips.begin(), tr->clips.end(), [](const Clip& a, const Clip& b) {
        return a.startSec < b.startSec;
    });
    return m_nextClipId - 1;
}

int32_t Composition::SplitClip(int32_t trackId, int32_t clipId, double timeSec) {
    Track* tr = FindTrack(trackId);
    if (!tr) return 0;
    for (size_t i = 0; i < tr->clips.size(); ++i) {
        Clip& left = tr->clips[i];
        if (left.id != clipId) continue;
        if (timeSec <= left.startSec + 0.001 || timeSec >= left.startSec + left.durationSec - 0.001) {
            return 0;
        }
        const double leftDur = timeSec - left.startSec;
        const double rightDur = left.durationSec - leftDur;

        Clip right = left;
        right.id = m_nextClipId++;
        right.name = left.name + " (Part 2)";
        right.startSec = timeSec;
        right.durationSec = rightDur;
        right.trimInSec = left.trimInSec + leftDur * left.speed;

        left.durationSec = leftDur;
        const int32_t newId = right.id;
        tr->clips.insert(tr->clips.begin() + static_cast<std::ptrdiff_t>(i + 1), std::move(right));
        return newId;
    }
    return 0;
}

bool Composition::SetKeyframe(int32_t trackId, int32_t clipId, std::string_view property, const Keyframe& kf) {
    Clip* cl = FindClip(trackId, clipId);
    if (!cl || property.empty()) return false;
    PropertyTrack* pt = nullptr;
    for (auto& anim : cl->animations) {
        if (anim.property == property) {
            pt = &anim;
            break;
        }
    }
    if (!pt) {
        cl->animations.push_back({ std::string(property), {} });
        pt = &cl->animations.back();
    }
    for (auto& existing : pt->keyframes) {
        if (std::abs(existing.timeSec - kf.timeSec) < 1e-4) {
            existing = kf;
            return true;
        }
    }
    pt->keyframes.push_back(kf);
    std::sort(pt->keyframes.begin(), pt->keyframes.end(), [](const Keyframe& a, const Keyframe& b) {
        return a.timeSec < b.timeSec;
    });
    return true;
}

float Composition::EvaluateProperty(int32_t trackId, int32_t clipId, std::string_view property,
                                    double timeSec, float fallback) const {
    const Clip* cl = FindClip(trackId, clipId);
    if (!cl) return fallback;
    for (const auto& anim : cl->animations) {
        if (anim.property != property || anim.keyframes.empty()) continue;
        const auto& kfs = anim.keyframes;
        if (timeSec <= kfs.front().timeSec) return kfs.front().value;
        if (timeSec >= kfs.back().timeSec) return kfs.back().value;
        for (size_t i = 0; i + 1 < kfs.size(); ++i) {
            if (timeSec >= kfs[i].timeSec && timeSec <= kfs[i + 1].timeSec) {
                const double span = kfs[i + 1].timeSec - kfs[i].timeSec;
                const float u = span > 1e-6 ? static_cast<float>((timeSec - kfs[i].timeSec) / span) : 0.0f;
                const float f = EvalEasing(u, kfs[i]);
                return kfs[i].value + (kfs[i + 1].value - kfs[i].value) * f;
            }
        }
    }
    return fallback;
}

bool Composition::SetClipGrade(int32_t trackId, int32_t clipId, const ColorGrade& grade) {
    Clip* cl = FindClip(trackId, clipId);
    if (!cl) return false;
    cl->grade = grade;
    return true;
}

bool Composition::SetTrackMuted(int32_t trackId, bool muted) {
    Track* tr = FindTrack(trackId);
    if (!tr) return false;
    tr->muted = muted;
    return true;
}

Track* Composition::FindTrack(int32_t trackId) {
    for (auto& tr : m_tracks) if (tr.id == trackId) return &tr;
    return nullptr;
}

const Track* Composition::FindTrack(int32_t trackId) const {
    for (const auto& tr : m_tracks) if (tr.id == trackId) return &tr;
    return nullptr;
}

Clip* Composition::FindClip(int32_t trackId, int32_t clipId) {
    Track* tr = FindTrack(trackId);
    if (!tr) return nullptr;
    for (auto& cl : tr->clips) if (cl.id == clipId) return &cl;
    return nullptr;
}

const Clip* Composition::FindClip(int32_t trackId, int32_t clipId) const {
    const Track* tr = FindTrack(trackId);
    if (!tr) return nullptr;
    for (const auto& cl : tr->clips) if (cl.id == clipId) return &cl;
    return nullptr;
}

std::string Composition::ExportJson() const {
    std::ostringstream os;
    os << "{\"width\":" << m_width << ",\"height\":" << m_height << ",\"fps\":" << m_fps
       << ",\"durationSec\":" << DurationSec() << ",\"tracks\":[";
    for (size_t ti = 0; ti < m_tracks.size(); ++ti) {
        const auto& tr = m_tracks[ti];
        if (ti > 0) os << ",";
        os << "{\"id\":" << tr.id << ",\"name\":\"" << EscapeJson(tr.name)
           << "\",\"kind\":" << static_cast<int>(tr.kind) << ",\"muted\":" << (tr.muted ? "true" : "false")
           << ",\"clips\":[";
        for (size_t ci = 0; ci < tr.clips.size(); ++ci) {
            const auto& cl = tr.clips[ci];
            if (ci > 0) os << ",";
            os << "{\"id\":" << cl.id << ",\"name\":\"" << EscapeJson(cl.name)
               << "\",\"startSec\":" << cl.startSec << ",\"durationSec\":" << cl.durationSec << "}";
        }
        os << "]}";
    }
    os << "]}";
    return os.str();
}

}  // namespace HLIB::Imaging
