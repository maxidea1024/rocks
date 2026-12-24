#include <Audio/Decibels.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioVisualization.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/Debug/DebugDraw.h>

// 재생, 듣는 자리, 감쇠 모양, 리버브 영역을 월드에 그린다(Docs/Design/AudioSystem 3.61.4절 — UE
// FAudioDebugger::DrawDebugInfo, AudioDebug.cpp).
namespace rocks {

namespace {

// 재생 자리와 가상 재생의 크기(cm)다(UE와 같다).
constexpr float PlaybackRadius = 10.0f;
constexpr int32 PlaybackSegments = 8;
constexpr float VirtualCrossSize = 20.0f;
// 듣는 자리다(UE와 같다).
constexpr double ListenerArrowLength = 30.0;
constexpr float ListenerArrowHead = 8.0f;
constexpr float ListenerThickness = 0.9f;
constexpr float ListenerRadius = 5.0f;
constexpr int32 ListenerSegments = 8;
// 감쇠 모양의 변 수와 색이다(UE와 같다 — 밖은 옅은 파랑, 안은 파랑).
constexpr int32 AreaSegments = 10;
constexpr Color OuterAreaColor = Color(155, 155, 255);
constexpr Color InnerAreaColor = Color(55, 55, 255);
constexpr int32 ZoneSegments = 16;
constexpr Color SilencedColor = Color(128, 128, 128);
// 크기 색의 아래 끝과 초록의 색상(도)이다. 빨강은 0도다.
constexpr float MinVolumeDb = -30.0f;
constexpr float MinVolumeLinear = 0.001f;
constexpr float GreenHue = 120.0f;
// 재생마다의 색상 간격이다(황금각 — 이웃 순번의 색이 멀다).
constexpr float PlaybackHueStep = 137.508f;
constexpr uint64 PlaybackHueCount = 360;
// 원뿔에서 구가 있는지 보는 하한이다(UE UE_KINDA_SMALL_NUMBER).
constexpr float MinConeSphereRadius = 1.0e-4f;

Color HueColor(float degrees) noexcept {
    return LinearColor(degrees, 1.0f, 1.0f).HSVToLinearRGB().ToSRGB();
}

// 0은 빨강, 1은 초록이다.
Color LevelColor(float level) noexcept {
    return HueColor(GreenHue * math::Clamp(level, 0.0f, 1.0f));
}

bool SameScene(AudioSceneId left, AudioSceneId right) noexcept {
    return left.index == right.index && left.epoch == right.epoch;
}

bool Matches(AudioVisualizationSource source, const AudioPlaybackSnapshot& playback) noexcept {
    switch (source) {
    case AudioVisualizationSource::All:
        break;
    case AudioVisualizationSource::Components:
        return playback.emitter.IsValid();
    case AudioVisualizationSource::Others:
        return !playback.emitter.IsValid();
    }

    return true;
}

void DrawAreaSphere(World& world, const Vec3d& center, float radius, float falloff) noexcept {
    if (falloff > 0.0f) {
        DrawDebugSphere(world, center, radius + falloff, AreaSegments, OuterAreaColor);
    }

    DrawDebugSphere(world, center, radius, AreaSegments,
                    falloff > 0.0f ? InnerAreaColor : OuterAreaColor);
}

void DrawAreaCone(World& world, const Vec3d& origin, const Vec3d& forward, float length,
                  float halfAngleDegrees, Color color) noexcept {
    const float angle = math::DegreesToRadians(halfAngleDegrees);
    DrawDebugCone(world, origin, forward, length, angle, angle, AreaSegments, color);
}

// 감쇠 모양이다(UE FAudioDebugger::RenderStatSounds — AudioDebug.cpp:2036–2107). 값이 1인 안쪽과
// falloff 끝을 두 색으로 그린다.
void DrawAttenuationArea(World& world, const AudioPlaybackSnapshot& playback) noexcept {
    const AudioAttenuationArea& area = playback.area;
    const Vec3 extents = area.extents;
    const float falloff = area.falloffDistance;
    const bool twoColors = falloff > 0.0f;
    const Color inner = twoColors ? InnerAreaColor : OuterAreaColor;
    switch (area.shape) {
    case SoundAttenuationShape::Sphere:
        DrawAreaSphere(world, playback.position, extents.x, falloff);
        break;
    case SoundAttenuationShape::Box: {
        const Vec3d extent(extents.x, extents.y, extents.z);
        if (twoColors) {
            DrawDebugBox(world, playback.position, extent + Vec3d(falloff, falloff, falloff),
                         playback.rotation, OuterAreaColor);
        }

        DrawDebugBox(world, playback.position, extent, playback.rotation, inner);
        break;
    }
    case SoundAttenuationShape::Capsule:
        if (twoColors) {
            DrawDebugCapsule(world, playback.position, extents.x + falloff, extents.y + falloff,
                             playback.rotation, OuterAreaColor);
        }

        DrawDebugCapsule(world, playback.position, extents.x, extents.y, playback.rotation, inner);
        break;
    case SoundAttenuationShape::Cone: {
        const Vec3d forward = playback.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
        const Vec3d origin = playback.position - forward * static_cast<double>(area.coneOffset);
        const float length = extents.x + area.coneOffset;
        if (twoColors || extents.z > 0.0f) {
            DrawAreaCone(world, origin, forward, length + falloff, extents.y + extents.z,
                         OuterAreaColor);
            DrawAreaCone(world, origin, forward, length, extents.y, InnerAreaColor);
        } else {
            DrawAreaCone(world, origin, forward, length, extents.y, OuterAreaColor);
        }

        if (math::Abs(area.coneSphereRadius) > MinConeSphereRadius) {
            DrawAreaSphere(world, origin, area.coneSphereRadius, area.coneSphereFalloffDistance);
        }

        break;
    }
    }
}

// scene의 World에 그릴 재생인지다. 아직 소리를 내지 않은 재생은 그리지 않는다(동시 발음 그룹이 바로
// 거두는 재생이 깜빡이지 않게 — UE PlaybackTimeNonVirtualized 0).
bool IsDrawn(const AudioPlaybackSnapshot& playback, AudioSceneId scene) noexcept {
    return playback.positioned && SameScene(playback.scene, scene) &&
           playback.activity != PlaybackActivity::Waiting;
}

// 같은 모양을 앞에서 이미 그렸는지다(같은 자리에 한꺼번에 여러 번 낸 소리).
bool DrewSameArea(Span<const AudioPlaybackSnapshot> playbacks, usize index,
                  AudioSceneId scene) noexcept {
    const AudioPlaybackSnapshot& playback = playbacks[index];
    for (usize earlier = 0; earlier < index; ++earlier) {
        const AudioPlaybackSnapshot& other = playbacks[earlier];
        // 구는 회전해도 같다.
        if (other.attenuated && other.asset == playback.asset &&
            other.position == playback.position && IsDrawn(other, scene) &&
            (playback.area.shape == SoundAttenuationShape::Sphere ||
             other.rotation == playback.rotation)) {
            return true;
        }
    }

    return false;
}

void DrawListener(World& world, const AudioListenerSnapshot& listener) noexcept {
    const auto arrow = [&](const Vec3d& axis, Color color) noexcept {
        const Vec3d tip =
            listener.position + listener.rotation.RotateVector(axis) * ListenerArrowLength;
        DrawDebugDirectionalArrow(world, listener.position, tip, ListenerArrowHead, color, false,
                                  -1.0f, DebugDepthGroup::Foreground, ListenerThickness);
    };
    arrow(Vec3d(1.0, 0.0, 0.0), Color::Red());
    arrow(Vec3d(0.0, 0.0, 1.0), Color::Blue());
    arrow(Vec3d(0.0, 1.0, 0.0), Color::Green());
    DrawDebugSphere(world, listener.position, ListenerRadius, ListenerSegments, Color::Magenta(),
                    false, -1.0f, DebugDepthGroup::Foreground);
}

// 듣는 자리가 든 영역은 노랑, 그 밖의 리버브 영역은 청록, 리버브를 쓰지 않는 영역은 회색이다.
void DrawReverbZone(World& world, const AudioReverbZoneSnapshot& zone, bool heard) noexcept {
    const Color color =
        heard ? Color::Yellow() : (zone.applyReverb ? Color::Cyan() : SilencedColor);
    const VolumeShape& shape = zone.shape;
    switch (shape.kind) {
    case VolumeShapeKind::Box:
        DrawDebugBox(world, shape.center, shape.boxHalfExtent, shape.rotation, color);
        break;
    case VolumeShapeKind::Sphere:
        DrawDebugSphere(world, shape.center, static_cast<float>(shape.radius), ZoneSegments, color);
        break;
    case VolumeShapeKind::Capsule:
        DrawDebugCapsule(world, shape.center, static_cast<float>(shape.halfHeight),
                         static_cast<float>(shape.radius), shape.rotation, color);
        break;
    }
}

} // namespace

Color AudioVisualizationColor(AudioVisualizationMode mode,
                              const AudioPlaybackSnapshot& playback) noexcept {
    if (playback.silenced) {
        return SilencedColor;
    }

    switch (mode) {
    case AudioVisualizationMode::Off:
        break;
    case AudioVisualizationMode::Volume:
        return LevelColor(playback.volume);
    case AudioVisualizationMode::VolumeDecibels:
        return LevelColor(1.0f -
                          audio::LinearToDecibels(playback.volume, MinVolumeLinear) / MinVolumeDb);
    case AudioVisualizationMode::Distance:
        // 최대 거리가 없으면(감쇠 없음) 어디서나 들리므로 초록이다.
        return LevelColor(
            playback.maxDistance > 0.0f ? 1.0f - playback.distance / playback.maxDistance : 1.0f);
    case AudioVisualizationMode::PerPlayback:
        return HueColor(static_cast<float>(playback.order % PlaybackHueCount) * PlaybackHueStep);
    case AudioVisualizationMode::Occlusion:
        return playback.occluded ? Color::Red() : Color::Green();
    }

    return Color::White();
}

void AudioWorldSubsystem::StopVisualizing() noexcept {
    if (visualizing_ && engine_ != nullptr) {
        engine_->EndInspection();
    }

    visualizing_ = false;
}

void AudioWorldSubsystem::Visualize(World& world) noexcept {
    const AudioVisualizationSettings settings = engine_ != nullptr && scene_.IsValid()
                                                    ? engine_->VisualizationSettings()
                                                    : AudioVisualizationSettings{};
    if (!settings.enabled) {
        StopVisualizing();
        return;
    }

    if (!visualizing_) {
        // 할당에 실패하면 다음 프레임에 다시 켠다.
        visualizing_ = engine_->BeginInspection().IsOk();
        if (!visualizing_) {
            return;
        }
    }

    const Span<const AudioPlaybackSnapshot> playbacks = engine_->PlaybackSnapshots();
    const PlaybackHandle selected = engine_->VisualizedPlayback();
    const bool onlySelected = selected.generation != 0;
    for (usize index = 0; index < playbacks.Size(); ++index) {
        const AudioPlaybackSnapshot& playback = playbacks[index];
        if (!IsDrawn(playback, scene_)) {
            continue;
        }

        if (playback.activity == PlaybackActivity::Virtual) {
            if (settings.virtualPlaybacks) {
                auto rotation = Rotator<double>::TryFromQuaternion(playback.rotation);
                DrawDebugCrosshairs(
                    world, playback.position, rotation ? rotation.Value() : Rotator<double>{},
                    VirtualCrossSize, Color::Blue(), false, -1.0f, DebugDepthGroup::Foreground);
            }
        } else if (settings.mode != AudioVisualizationMode::Off &&
                   Matches(settings.source, playback)) {
            DrawDebugSphere(world, playback.position, PlaybackRadius, PlaybackSegments,
                            AudioVisualizationColor(settings.mode, playback), false, -1.0f,
                            DebugDepthGroup::Foreground);
        }

        if (settings.attenuation && playback.attenuated &&
            (onlySelected ? playback.handle == selected
                          : !DrewSameArea(playbacks, index, scene_))) {
            DrawAttenuationArea(world, playback);
        }
    }

    uint64 heardZone = 0;
    for (const AudioListenerSnapshot& listener : engine_->ListenerSnapshots()) {
        if (!SameScene(listener.scene, scene_)) {
            continue;
        }

        heardZone = listener.reverbZone;
        if (settings.listeners) {
            DrawListener(world, listener);
        }
    }

    for (uint32 index = 0; settings.reverbZones && index < engine_->ReverbZoneCount(); ++index) {
        const AudioReverbZoneSnapshot zone = engine_->ReverbZoneAt(index);
        if (SameScene(zone.scene, scene_)) {
            DrawReverbZone(world, zone, zone.id == heardZone);
        }
    }
}

} // namespace rocks
