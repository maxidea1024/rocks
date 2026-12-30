#include "MaterialSceneRoughRefraction.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr IntVec2 RenderSize(256, 128);
// view 사각형이 버퍼 원점에 있지 않아야 texel과 view 좌표를 섞은 셰이더를 찾는다.
constexpr IntVec2 RectMin(32, 16);
constexpr IntVec2 BufferSize(320, 160);
constexpr double NearPlane = 10.0;
constexpr float PreExposure = 2.0f;
// cube 메시의 한 변(cm)이다.
constexpr double MeshSide = 100.0;
constexpr double WallFront = 300.0;
constexpr double WallHalf = 2000.0;
constexpr double FarPanelFront = 60.0;
constexpr double NearPanelFront = 240.0;
constexpr double PanelHalfThickness = 5.0;
constexpr double PanelHalfWidth = 1000.0;
constexpr double PanelHalfHeight = 500.0;
// 판 재질의 원본 값이다.
constexpr double PanelOpacity = 0.5;
constexpr double PanelRoughness = 0.6;
constexpr float MaxScreenPercent = 20.0f;
constexpr float MaxLuminance = 100.0f;
// 판마다 보는 행과 두 판이 같이 쓰는 열(view 좌표)이다. 판의 이음매와 화면 가장자리를 뺀다.
constexpr int32 PanelRowMargin = 16;
constexpr int32 PanelRows = 32;
constexpr int32 FirstColumn = 48;
constexpr int32 LastColumn = 208;
constexpr double SharpTolerance = 2.0e-3;
constexpr double BlurTolerance = 0.015;
// 흔든 화소 하나와 한 열 평균의 허용 오차(벽 두 색 차이의 배율)다.
constexpr double DitherTolerance = 0.12;
constexpr double DitherMeanTolerance = 0.03;
// 경계가 16%에서 84%까지 변하는 폭의 반은 정규분포의 표준편차다.
constexpr double DeviationLow = 0.1587;
constexpr double DeviationHigh = 0.8413;
constexpr double DeviationTolerance = 0.1;

// 벽 경계(왼쪽 0, 오른쪽 1)를 가로 한 줄로 만든 배경 밉이다. 벽이 세로로 고르므로 셰이더의 2차원
// 밉과 같은 값이다.
class EdgeProfile {
public:
    EdgeProfile() noexcept {
        double sharp[LevelCount][Width] = {};
        for (int32 x = Width / 2; x < Width; ++x) {
            sharp[0][x] = 1.0;
        }

        for (int32 level = 1; level < LevelCount; ++level) {
            for (int32 x = 0; x < Width >> level; ++x) {
                sharp[level][x] = 0.5 * (sharp[level - 1][2 * x] + sharp[level - 1][2 * x + 1]);
            }
        }

        const render::RoughRefractionBlurTaps blur = render::MakeRoughRefractionBlurTaps();
        for (int32 level = 0; level < LevelCount; ++level) {
            for (int32 x = 0; x < Width >> level; ++x) {
                double sum = level == 0 ? sharp[0][x] : 0.0;
                for (const Vec2d& tap : blur.taps) {
                    sum +=
                        level == 0 ? 0.0 : tap.y * Bilinear(sharp[level], level, x + 0.5 + tap.x);
                }

                mips[level][x] = sum;
            }
        }
    }

    // view 열 x의 중심을 밉 mip에서 읽은 값이다.
    double At(int32 x, double mip) const noexcept {
        const int32 lower = math::Clamp(static_cast<int32>(mip), 0, LevelCount - 1);
        const int32 upper = math::Min(lower + 1, LevelCount - 1);
        const double fraction = mip - static_cast<double>(lower);
        const auto level = [&](int32 index) noexcept {
            return Bilinear(mips[index], index, (x + 0.5) / static_cast<double>(1 << index));
        };
        return level(lower) * (1.0 - fraction) + level(upper) * fraction;
    }

private:
    static constexpr int32 Width = RenderSize.x;
    static constexpr int32 LevelCount = 6;

    static double Bilinear(const double* row, int32 level, double position) noexcept {
        const int32 last = (Width >> level) - 1;
        const double texel = position - 0.5;
        const int32 left = static_cast<int32>(platform::PlatformMath::Floor(texel));
        const double fraction = texel - static_cast<double>(left);
        return row[math::Clamp(left, 0, last)] * (1.0 - fraction) +
               row[math::Clamp(left + 1, 0, last)] * fraction;
    }

    double mips[LevelCount][Width] = {};
};

double PanelFront(RoughRefractionFrame frame) noexcept {
    return frame == RoughRefractionFrame::NarrowBlur ? NearPanelFront : FarPanelFront;
}

// 화면에서 벽 경계가 흐려지는 표준편차(px)다. 거리와 픽셀 반경이 시선마다 같은 비율로 늘어 화면
// 전체에서 같다.
double BlurDeviation(RoughRefractionFrame frame, const render::RenderView& view) noexcept {
    const double variance = render::LobeRoughnessToVariance(PanelRoughness) * PanelOpacity;
    const double roughness = render::LobeVarianceToRoughness(variance);
    const Vec2d tangent(1.0 / view.viewToClip.At(0, 0), 1.0 / view.viewToClip.At(1, 1));
    const double radius =
        render::RoughRefractionPixelRadius(WallFront * 0.01, tangent, view.renderSize, false);
    return render::RoughRefractionDeviation(roughness) * (WallFront - PanelFront(frame)) / radius;
}

Vec3d ColorAt(const Array<uint8>& image, int32 x, int32 y) noexcept {
    const usize pixel = static_cast<usize>(y + RectMin.y) * static_cast<usize>(BufferSize.x) +
                        static_cast<usize>(x + RectMin.x);
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data()) + pixel * 4;
    const auto channel = [halves](uint32 index) noexcept {
        return static_cast<double>(platform::PlatformMath::HalfToFloat(halves[index])) /
               static_cast<double>(PreExposure);
    };
    return Vec3d(channel(0), channel(1), channel(2));
}

// 화소의 색을 벽 왼쪽 0, 오른쪽 1로 되돌린다(판이 통과시킨 몫으로 나눈다).
double EdgeFraction(const Vec3d& color, const RoughRefractionWall& wall) noexcept {
    const Vec3d span = wall.right - wall.left;
    return Dot(color * (1.0 / (1.0 - PanelOpacity)) - wall.left, span) / Dot(span, span);
}

struct PanelErrors {
    double maximum = 0.0;
    double columnMean = 0.0;
    double deviation = 0.0;
};

// 판 하나의 행들을 기대 단면과 비교한다. coverage는 흐린 배경을 섞는 몫이다.
PanelErrors MeasurePanel(const Array<uint8>& color, const RoughRefractionWall& wall,
                         const EdgeProfile& profile, double mip, double coverage,
                         int32 firstRow) noexcept {
    PanelErrors errors;
    double previous = 0.0;
    double low = 0.0;
    double high = 0.0;
    for (int32 x = FirstColumn; x < LastColumn; ++x) {
        const double sharp = profile.At(x, 0.0);
        const double expected = sharp + (profile.At(x, mip) - sharp) * coverage;
        double sum = 0.0;
        for (int32 y = firstRow; y < firstRow + PanelRows; ++y) {
            const double value = EdgeFraction(ColorAt(color, x, y), wall);
            errors.maximum = math::Max(errors.maximum, math::Abs(value - expected));
            sum += value;
        }

        const double mean = sum / PanelRows;
        errors.columnMean = math::Max(errors.columnMean, math::Abs(mean - expected));
        // 두 열 사이에서 기준값을 지나는 자리다.
        const auto crossing = [&](double level, double& position) noexcept {
            if (x > FirstColumn && previous < level && mean >= level) {
                position = x - 1 + (level - previous) / (mean - previous);
            }
        };
        crossing(DeviationLow, low);
        crossing(DeviationHigh, high);
        previous = mean;
    }

    errors.deviation = 0.5 * (high - low);
    return errors;
}

} // namespace

render::ViewDesc MakeRoughRefractionView(render::RenderPath path,
                                         RoughRefractionFrame frame) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.nearPlane = NearPlane;
    view.viewRectMin = RectMin;
    view.renderSize = RenderSize;
    view.bufferSize = BufferSize;
    view.outputSize = RenderSize;
    view.renderPath = path;
    view.preExposure = PreExposure;
    view.frameIndex = static_cast<uint32>(frame);
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RoughRefractionSettings RoughRefractionSceneSettings(RoughRefractionFrame frame) noexcept {
    const bool temporal = frame >= RoughRefractionFrame::TemporalStart;
    render::RoughRefractionSettings settings;
    settings.blur = frame != RoughRefractionFrame::BlurOff;
    settings.maxScreenPercent = MaxScreenPercent;
    settings.temporalAntiAliasing = temporal;
    settings.maxLuminance = MaxLuminance;
    settings.dithering = temporal ? render::RoughRefractionSettings{}.dithering : 0.0f;
    return settings;
}

Mat4d RoughRefractionTransform(RoughRefractionObject object, RoughRefractionFrame frame) noexcept {
    const auto box = [](const Vec3d& half, const Vec3d& center) noexcept {
        const Vec3d scale = half * (2.0 / MeshSide);
        return Mat4d::FromRows(Vec4d(scale.x, 0.0, 0.0, 0.0), Vec4d(0.0, scale.y, 0.0, 0.0),
                               Vec4d(0.0, 0.0, scale.z, 0.0),
                               Vec4d(center.x, center.y, center.z, 1.0));
    };
    if (object == RoughRefractionObject::LeftWall || object == RoughRefractionObject::RightWall) {
        const double side = object == RoughRefractionObject::LeftWall ? -1.0 : 1.0;
        return box(Vec3d(WallHalf, WallHalf, WallHalf),
                   Vec3d(WallFront + WallHalf, side * WallHalf, 0.0));
    }

    const double side = object == RoughRefractionObject::UpperPanel ? 1.0 : -1.0;
    return box(Vec3d(PanelHalfThickness, PanelHalfWidth, PanelHalfHeight),
               Vec3d(PanelFront(frame) + PanelHalfThickness, 0.0, side * PanelHalfHeight));
}

void CheckRoughRefraction(const char* label, RoughRefractionFrame frame,
                          const render::RenderView& view, const RoughRefractionWall& wall,
                          const Array<uint8>& color, DecalCheck check) noexcept {
    const bool complete =
        color.Size() == static_cast<usize>(BufferSize.x) * static_cast<usize>(BufferSize.y) * 8;
    check(complete, "scene RR color reads back");
    if (!complete) {
        return;
    }

    const bool blurred = frame != RoughRefractionFrame::BlurOff;
    const bool dithered = frame >= RoughRefractionFrame::TemporalStart;
    const double deviation = blurred ? BlurDeviation(frame, view) : 0.0;
    const double maxMip =
        render::RoughRefractionMaxMip(static_cast<double>(MaxScreenPercent), view.renderSize.x);
    const double mip = render::RoughRefractionMip(deviation, maxMip);
    const EdgeProfile profile;
    const PanelErrors upper =
        MeasurePanel(color, wall, profile, mip, blurred ? 1.0 : 0.0, PanelRowMargin);
    const PanelErrors lower = MeasurePanel(color, wall, profile, mip, blurred ? PanelOpacity : 0.0,
                                           view.renderSize.y - PanelRowMargin - PanelRows);
    printf("    scene RR %s frame %u: blur %.3f px (measured %.3f), mip %.3f, coverage ignored "
           "error %.5f mean %.5f, coverage accounted error %.5f mean %.5f\n",
           label, static_cast<uint32>(frame), deviation, upper.deviation, mip, upper.maximum,
           upper.columnMean, lower.maximum, lower.columnMean);
    if (!blurred) {
        check(upper.maximum <= SharpTolerance && lower.maximum <= SharpTolerance,
              "scene RR without blur leaves the wall edge sharp behind both panels");
        return;
    }

    if (dithered) {
        check(upper.maximum <= DitherTolerance && lower.maximum <= DitherTolerance &&
                  upper.columnMean <= DitherMeanTolerance &&
                  lower.columnMean <= DitherMeanTolerance,
              "scene RR with temporal filtering and dithering keeps the blurred wall edge");
        return;
    }

    check(upper.maximum <= BlurTolerance,
          "scene RR a panel that ignores coverage shows the blurred background");
    check(lower.maximum <= BlurTolerance,
          "scene RR a panel that uses coverage mixes the blurred and the sharp background");
    check(math::Abs(upper.deviation - deviation) <= DeviationTolerance * deviation,
          "scene RR the blur width follows the roughness and the distance behind the panel");
}

} // namespace sandbox
