#include "VisualizeMotionReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>

namespace sandbox::visualize_motion_test {

namespace {

using namespace rocks;
using platform::PlatformMath;

constexpr float ArrowTile = 48.0f;
constexpr float MeterOffset = 5.0f;
constexpr float MeterHeight = 20.0f;
constexpr float MeterGamma = 1.0f / 2.2f;
constexpr float MinDeviceZ = 1.0e-6f;
constexpr float LuminanceWeights[3] = {0.2126390059f, 0.7151686788f, 0.0721923154f};
constexpr float Plasma[7][3] = {{0.05873234392399702f, 0.02333670892565664f, 0.5433401826748754f},
                                {2.176514634195958f, 0.2383834171260182f, 0.7539604599784036f},
                                {-2.689460476458034f, -7.455851135738909f, 3.110799939717086f},
                                {6.130348345893603f, 42.3461881477227f, -28.51885465332158f},
                                {-11.10743619062271f, -82.66631109428045f, 60.13984767418263f},
                                {10.02306557647065f, 71.41361770095349f, -54.07218655560067f},
                                {-3.658713842777788f, -22.93153465461149f, 18.19190778539828f}};

float Frac(float value) noexcept {
    return value - math::Floor(value);
}

float Saturate(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

Vec3 Mix(const Vec3& a, const Vec3& b, float t) noexcept {
    return Vec3(math::Lerp(a.x, b.x, t), math::Lerp(a.y, b.y, t), math::Lerp(a.z, b.z, t));
}

float Length(Vec2 value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y);
}

Vec4d ClipAt(Vec2 uv, float deviceZ) noexcept {
    return Vec4d(double{uv.x} * 2.0 - 1.0, 1.0 - double{uv.y} * 2.0, double{deviceZ}, 1.0);
}

Vec2 ViewportUv(const Vec4d& clip) noexcept {
    const double w = math::Max(clip.w, double{render::RendererVelocityMinClipW});
    return Vec2(static_cast<float>(clip.x / w * 0.5 + 0.5),
                static_cast<float>(clip.y / w * -0.5 + 0.5));
}

Motion LoadMotion(const Source& source, Vec2 uv) noexcept {
    const IntVec2 size = source.rectSize;
    const int32 x = math::Clamp(static_cast<int32>(math::Floor(uv.x * static_cast<float>(size.x))),
                                0, size.x - 1);
    const int32 y = math::Clamp(static_cast<int32>(math::Floor(uv.y * static_cast<float>(size.y))),
                                0, size.y - 1);
    Motion motion;
    motion.deviceZ = source.depth->At(source.rectMin.x + x, source.rectMin.y + y, 0);
    if (source.velocity != nullptr) {
        const float* encoded = source.velocity->Texel(source.rectMin.x + x, source.rectMin.y + y);
        if (encoded[0] < render::RendererVelocityNotWrittenMarker) {
            motion.written = true;
            motion.delta = Vec2(-encoded[0], -encoded[1]);
            return motion;
        }
    }

    const Vec4d clip = ClipAt(uv, motion.deviceZ);
    const Vec2 current = ViewportUv(clip);
    const Vec2 previous = ViewportUv(clip * source.clipToPrevClip);
    const float limit = render::RendererVelocityMaxMagnitude;
    const float scale = source.orthographic ? motion.deviceZ : 1.0f;
    motion.delta = Vec2(-math::Clamp(previous.x - current.x, -limit, limit) * scale,
                        -math::Clamp(previous.y - current.y, -limit, limit) * scale);
    return motion;
}

float Checker(const Vec3& position) noexcept {
    const float sum = (Frac(position.x) >= 0.5f ? 1.0f : 0.0f) +
                      (Frac(position.y) >= 0.5f ? 1.0f : 0.0f) +
                      (Frac(position.z) >= 0.5f ? 1.0f : 0.0f);
    return math::Fmod(sum, 2.0f);
}

float Checkerboard(const render::MotionBlurVisualization& visualization, Vec2 uv,
                   float deviceZ) noexcept {
    const Vec4d world =
        ClipAt(uv, math::Max(deviceZ, MinDeviceZ)) * visualization.clipToTranslatedWorld;
    const double period = render::VisualizeMotionCheckerPeriod;
    const auto wrapped = [period, &world](double value, float origin) noexcept {
        const double position = (value / world.w + double{origin}) / period;
        return static_cast<float>(position - math::Floor(position));
    };
    const Vec3 position(wrapped(world.x, visualization.worldOrigin.x),
                        wrapped(world.y, visualization.worldOrigin.y),
                        wrapped(world.z, visualization.worldOrigin.z));
    return (Checker(position) * 0.1f + Checker(position * 8.0f) * 0.3f +
            Checker(position * 64.0f) * 0.6f) *
           0.3f;
}

float MeterValue(float magnitude) noexcept {
    return PlatformMath::Pow(math::Max(Saturate(magnitude), 1.0e-8f), MeterGamma);
}

Vec3 PlasmaColor(float value) noexcept {
    const float x = Saturate(value);
    float color[3] = {};
    for (uint32 channel = 0; channel < 3; ++channel) {
        for (int32 power = 6; power >= 0; --power) {
            color[channel] = color[channel] * x + Plasma[power][channel];
        }

        color[channel] = Saturate(color[channel]);
    }

    return Vec3(color[0], color[1], color[2]);
}

Vec3 DirectionColor(Vec2 direction, float magnitude) noexcept {
    if (!(magnitude > 0.0f)) {
        return Vec3(0.0f, 0.0f, 0.0f);
    }

    const float hue = Frac(math::Atan2(direction.y, direction.x) / (2.0f * math::Pi<float>)+1.0f);
    const float value = MeterValue(magnitude);
    const auto ramp = [hue, value](float offset) noexcept {
        const float k = Frac(hue + offset / 6.0f) * 6.0f;
        const float linear = Saturate(math::Abs(k - 3.0f) - 1.0f);
        return value * (linear * linear * (3.0f - 2.0f * linear));
    };
    return Vec3(ramp(0.0f), ramp(4.0f), ramp(2.0f));
}

// 방식 1(방향·크기)·2(크기)의 색과 왼쪽 위 눈금이다. pixels는 y 위쪽이다.
Vec3 EncodedColor(int32 mode, const Vec3& color, Vec2 position, Vec2 pixels) noexcept {
    const float reach = Length(pixels);
    const float magnitude = reach / ArrowTile;
    if (mode == 1) {
        const Vec2 wheel(position.x - (ArrowTile + MeterOffset),
                         position.y - (ArrowTile + MeterOffset));
        const float distance = Length(wheel);
        if (distance < ArrowTile) {
            return DirectionColor(Vec2(wheel.x, -wheel.y), distance / ArrowTile);
        }

        return reach > 0.0f ? DirectionColor(pixels, magnitude) : color;
    }

    const Vec2 bar(position.x - MeterOffset, position.y - MeterOffset);
    if (bar.x >= 0.0f && bar.y >= 0.0f && bar.x < ArrowTile && bar.y < MeterHeight) {
        return PlasmaColor(MeterValue(bar.x / ArrowTile));
    }

    return reach > 0.0f ? PlasmaColor(MeterValue(magnitude)) : color;
}

float ArrowMask(Vec2 offset, Vec2 direction) noexcept {
    const float reach = Length(direction);
    if (!(reach > 0.0f)) {
        return 0.0f;
    }

    const Vec2 unit(direction.x / reach, direction.y / reach);
    const float along = reach - (unit.x * offset.x + unit.y * offset.y);
    const float thickness = 1.0f + Frac(along / 8.0f) * 2.0f;
    const float across = math::Abs(unit.y * offset.x - unit.x * offset.y);
    return Saturate(thickness - across) * Saturate(reach - Length(offset));
}

} // namespace

MotionBlurPixel MotionBlurReference(const Source& source,
                                    const render::MotionBlurVisualization& visualization,
                                    IntVec2 size, int32 x, int32 y) noexcept {
    const Vec2 rect(static_cast<float>(source.rectSize.x), static_cast<float>(source.rectSize.y));
    const Vec2 position(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
    const Vec2 uv(position.x / static_cast<float>(size.x), position.y / static_cast<float>(size.y));
    const Vec2 pixel(uv.x * rect.x, uv.y * rect.y);
    const Vec2 center((math::Floor(pixel.x / ArrowTile) + 0.5f) * ArrowTile,
                      (math::Floor(pixel.y / ArrowTile) + 0.5f) * ArrowTile);
    const Motion here = LoadMotion(source, uv);
    const Motion tile = LoadMotion(source, Vec2(center.x / rect.x, center.y / rect.y));

    const float checker =
        visualization.debugInformation ? Checkerboard(visualization, uv, here.deviceZ) : 0.0f;
    const Vec3 tint = here.written ? Vec3(0.5f, 0.5f, 0.2f) : Vec3(0.5f, 0.5f, 0.5f);
    Vec3 color = Mix(Vec3(checker, checker, checker), tint, 0.45f);
    if (visualization.mode != 0) {
        const Vec2 pixels(here.delta.x * 2.0f * rect.x, -here.delta.y * 2.0f * rect.y);
        color = EncodedColor(visualization.mode, color, position, pixels);
    }

    const Vec2 offset(pixel.x - center.x, pixel.y - center.y);
    const Vec2 direction(tile.delta.x * rect.x, tile.delta.y * rect.y);
    const Vec3 arrowColor = tile.written ? Vec3(1.0f, 1.0f, 0.0f) : Vec3(0.7f, 0.7f, 0.7f);
    color = color * math::Lerp(1.0f, 0.3f, Saturate(3.0f - Length(offset)));
    const float arrow = ArrowMask(offset, direction);
    color = Mix(color, arrowColor, arrow);
    const float previous = Length(Vec2(offset.x + direction.x, offset.y + direction.y));
    const float dot = Saturate(4.0f - previous);
    color = Mix(color, arrowColor, dot);
    color = Mix(color, Vec3(0.0f, 0.0f, 0.0f), Saturate(2.5f - previous));

    MotionBlurPixel out;
    out.color = color;
    out.arrow = arrow;
    out.written = here.written;
    out.sky = !(here.deviceZ > 0.0f);
    return out;
}

ReprojectionPixel ReprojectionReference(const Source& source, const Image& color,
                                        const Image& previous, int32 x, int32 y) noexcept {
    const IntVec2 size = color.Size();
    const Vec2 uv((static_cast<float>(x) + 0.5f) / static_cast<float>(size.x),
                  (static_cast<float>(y) + 0.5f) / static_cast<float>(size.y));
    const Motion motion = LoadMotion(source, uv);
    const float* now = color.Texel(x, y);
    float luminance = 0.0f;
    for (uint32 channel = 0; channel < 3; ++channel) {
        luminance += now[channel] * LuminanceWeights[channel];
    }

    ReprojectionPixel out;
    out.written = motion.written;
    if (!motion.written) {
        const bool bright = ((x >> 4) & 1) == ((y >> 4) & 1);
        for (uint32 channel = 0; channel < 3; ++channel) {
            out.color[channel] = luminance * (bright ? 0.5f : 0.25f);
        }

        out.color[3] = now[3];
        return out;
    }

    const IntVec2 before = previous.Size();
    const float left = math::Clamp((uv.x - motion.delta.x) * static_cast<float>(before.x) - 0.5f,
                                   0.0f, static_cast<float>(before.x - 1));
    const float top = math::Clamp((uv.y - motion.delta.y) * static_cast<float>(before.y) - 0.5f,
                                  0.0f, static_cast<float>(before.y - 1));
    const int32 x0 = static_cast<int32>(math::Floor(left));
    const int32 y0 = static_cast<int32>(math::Floor(top));
    const int32 x1 = math::Min(x0 + 1, before.x - 1);
    const int32 y1 = math::Min(y0 + 1, before.y - 1);
    float moved[4] = {};
    float previousLuminance = 0.0f;
    for (uint32 channel = 0; channel < 4; ++channel) {
        const float blend = left - static_cast<float>(x0);
        const float upper =
            math::Lerp(previous.At(x0, y0, channel), previous.At(x1, y0, channel), blend);
        const float lower =
            math::Lerp(previous.At(x0, y1, channel), previous.At(x1, y1, channel), blend);
        moved[channel] = math::Lerp(upper, lower, top - static_cast<float>(y0));
        previousLuminance += channel < 3 ? moved[channel] * LuminanceWeights[channel] : 0.0f;
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out.color[channel] =
            (luminance + previousLuminance) * 0.5f + math::Abs(now[channel] - moved[channel]);
    }

    out.color[3] = math::Min(now[3], moved[3]);
    return out;
}

} // namespace sandbox::visualize_motion_test
