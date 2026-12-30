#include "MaterialSceneRadiaOcclusion.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RadiaProbeLayout.h>
#include <stdio.h>

#include "MaterialSceneRadiaCommon.h"

using namespace rocks;

namespace sandbox {

namespace {

using platform::PlatformMath;
using radia_test::PixelAlpha;
using radia_test::PixelColor;
using radia_test::RadiaCameraRays;
using radia_test::RadiaSurfaceHit;
using radia_test::TraceObjects;

constexpr double HalfPi = math::Pi<double> * 0.5;
constexpr uint32 OcclusionPixelStep = 3;
// 무작위 회전과 걸음의 자리를 고르게 나눈 수다.
constexpr uint32 OcclusionTurns = 8;
constexpr uint32 OcclusionShifts = 4;
// 이 픽셀 안에 다른 면이 있으면 견주지 않는다. 절반 해상도의 깊이가 그 면을 볼 수 있다.
constexpr int32 OcclusionEdgePixels = 4;
constexpr double OcclusionFloor = 0.03;
constexpr double OcclusionOpen = 0.97;
constexpr double OcclusionCorner = 0.9;
constexpr double OcclusionPixelTolerance = 0.12;
constexpr double OcclusionAverageTolerance = 0.05;
constexpr double OcclusionDirectionCosine = 0.95;
constexpr uint32 OcclusionWrongShare = 10;
// 광선으로 찾는 답의 묶음 수와, 한 묶음의 광선 수다(모으기 품질 1의 한 픽셀과 같다).
constexpr uint32 OcclusionRaySets = 96;
constexpr uint32 OcclusionSetRays = 4;

struct OcclusionAnswer {
    // 이웃 프레임을 평균한 벡터의 길이다.
    double open = 0.0;
    // 막히지 않은 비율이다. 광선 넷의 방향은 묶음마다 흩어져서, 하나도 막히지 않아도 open은 1보다
    // 작다.
    double share = 0.0;
    Vec3d direction = Vec3d::Zero();
};

struct OcclusionSetup {
    const render::ViewDesc& view;
    RadiaCameraRays rays;
    Vec3d right;
    Vec3d up;
    Vec3d forward;
    double radius;
    const render::RadiaOcclusionSettings& settings;
};

// 화면의 자리 (column, row)에 보이는 것이 만드는 수평선의 cos이다. 더 높을 때만 바꾼다.
double RaiseHorizon(const OcclusionSetup& setup, const RadiaSurfaceHit& surface,
                    const Vec3d& toCamera, double column, double row, double low,
                    double horizon) noexcept {
    const IntVec2 size = setup.view.renderSize;
    if (column < 0.0 || row < 0.0 || column >= size.x || row >= size.y) {
        return horizon;
    }

    const RadiaSurfaceHit seen =
        TraceObjects(setup.view.cameraLocation, setup.rays.DirectionOf(column - 0.5, row - 0.5));
    if (!seen.found) {
        return horizon;
    }

    const Vec3d delta = seen.position - surface.position;
    const double depth = Dot(surface.position - setup.view.cameraLocation, setup.forward);
    const double reject = depth * setup.settings.foregroundFraction;
    const double fade = math::Min(math::Abs(Dot(delta, setup.forward)) / reject, 1.0);
    const double cosine = Dot(delta, toCamera) / math::Max(delta.Length(), 1.0e-4);
    return math::Max(
        horizon,
        math::Lerp(cosine, low,
                   PlatformMath::Pow(fade, static_cast<double>(setup.settings.foregroundPower))));
}

// 시선에서 end까지 cos(θ − normal) · |sin θ|를 무게로 모은 비율(z)과 방향(x 살피는 쪽, y 시선
// 쪽)이다.
Vec3d IntegrateArc(double end, double normal) noexcept {
    constexpr uint32 Steps = 32;
    Vec3d sum = Vec3d::Zero();
    for (uint32 step = 0; step < Steps; ++step) {
        const double angle = end * (step + 0.5) / Steps;
        const double sine = PlatformMath::Sin(angle);
        const double weight = math::Max(PlatformMath::Cos(angle - normal), 0.0) * math::Abs(sine) *
                              math::Abs(end) / Steps;
        sum = sum + Vec3d(sine, PlatformMath::Cos(angle), 1.0) * weight;
    }

    return sum;
}

// 한 번의 무작위 회전(turn)과 걸음의 자리(shift)로 찾은 답이다.
OcclusionAnswer FindOcclusion(const OcclusionSetup& setup, const RadiaSurfaceHit& surface,
                              Vec2d pixel, double turn, double shift) noexcept {
    const Vec3d toCamera = (setup.view.cameraLocation - surface.position).TryNormalize().Value();
    double open = 0.0;
    double whole = 0.0;
    Vec3d bent = Vec3d::Zero();
    for (uint32 slice = 0; slice < setup.settings.slices; ++slice) {
        const double angle = (slice + turn) / setup.settings.slices * math::Pi<double>;
        const Vec2d along(PlatformMath::Cos(angle), PlatformMath::Sin(angle));
        const Vec3d direction = setup.right * along.x + setup.up * along.y;
        const Vec3d side = (direction - toCamera * Dot(direction, toCamera)).TryNormalize().Value();
        const double sideways = Dot(surface.normal, side);
        const double toward = Dot(surface.normal, toCamera);
        const double length = math::Sqrt(sideways * sideways + toward * toward);
        const double normal = PlatformMath::Atan2(sideways, toward);
        const double lowAhead = PlatformMath::Cos(normal + HalfPi);
        const double lowBehind = PlatformMath::Cos(normal - HalfPi);
        double ahead = lowAhead;
        double behind = lowBehind;
        for (uint32 step = 0; step < setup.settings.steps; ++step) {
            const double fraction = (step + shift) / setup.settings.steps;
            const Vec2d offset =
                Vec2d(along.x, -along.y) * (fraction * fraction * setup.radius + 1.0);
            ahead = RaiseHorizon(setup, surface, toCamera, pixel.x + offset.x, pixel.y + offset.y,
                                 lowAhead, ahead);
            behind = RaiseHorizon(setup, surface, toCamera, pixel.x - offset.x, pixel.y - offset.y,
                                  lowBehind, behind);
        }

        const Vec3d arc = IntegrateArc(-math::Acos(math::Clamp(behind, -1.0, 1.0)), normal) +
                          IntegrateArc(math::Acos(math::Clamp(ahead, -1.0, 1.0)), normal);
        const Vec3d full =
            IntegrateArc(normal - HalfPi, normal) + IntegrateArc(normal + HalfPi, normal);
        open += arc.z * length;
        whole += full.z * length;
        bent = bent + (side * arc.x + toCamera * arc.y) * length;
    }

    OcclusionAnswer answer;
    answer.open = math::Clamp(open / math::Max(whole, 1.0e-6), OcclusionFloor, 1.0);
    answer.direction = bent.NormalizedOr(surface.normal);
    return answer;
}

// 여러 프레임의 평균이다. 셰이더처럼 방향 × 비율을 더한다.
OcclusionAnswer AverageOcclusion(const OcclusionSetup& setup, const RadiaSurfaceHit& surface,
                                 Vec2d pixel) noexcept {
    Vec3d sum = Vec3d::Zero();
    for (uint32 turn = 0; turn < OcclusionTurns; ++turn) {
        for (uint32 shift = 0; shift < OcclusionShifts; ++shift) {
            const OcclusionAnswer one =
                FindOcclusion(setup, surface, pixel, (turn + 0.5) / OcclusionTurns,
                              (shift + 0.5) / OcclusionShifts);
            sum = sum + one.direction * one.open;
        }
    }

    sum = sum * (1.0 / (OcclusionTurns * OcclusionShifts));
    OcclusionAnswer answer;
    answer.open = sum.Length();
    answer.share = answer.open;
    answer.direction = sum.NormalizedOr(surface.normal);
    return answer;
}

// 정수 하나에서 [0, 1)의 수를 낸다(PCG 출력 순열).
double OcclusionNumber(uint32& state) noexcept {
    state = state * 747796405u + 2891336453u;
    const uint32 word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return static_cast<double>((word >> 22u) ^ word) / 4294967296.0;
}

// 표면에서 그 깊이의 픽셀 하나가 덮는 world 폭(cm)이다.
double PixelWorldSize(const OcclusionSetup& setup, const RadiaSurfaceHit& surface) noexcept {
    const double width = setup.view.renderSize.x;
    const Vec3d edge = setup.rays.DirectionOf(width - 0.5, setup.view.renderSize.y * 0.5 - 0.5);
    const double tangent = Dot(edge, setup.right) / Dot(edge, setup.forward);
    const double depth = Dot(surface.position - setup.view.cameraLocation, setup.forward);
    return 2.0 * depth * tangent / width;
}

// 셰이더처럼 코사인 분포의 광선 네 개로 열린 방향의 합 ÷ 모든 방향의 합의 길이를 구하고, 여러
// 묶음을 평균한다.
OcclusionAnswer TracedOcclusion(const OcclusionSetup& setup, const RadiaSurfaceHit& surface,
                                float normalBias, uint32 seed) noexcept {
    const double reach = setup.radius * PixelWorldSize(setup, surface);
    const Vec3d start = surface.position + surface.normal * static_cast<double>(normalBias);
    // 법선은 축과 나란하다.
    const Vec3d tangent(surface.normal.y, surface.normal.z, surface.normal.x);
    const Vec3d bitangent = Cross(surface.normal, tangent);
    uint32 state = seed;
    Vec3d sum = Vec3d::Zero();
    uint32 misses = 0;
    for (uint32 set = 0; set < OcclusionRaySets; ++set) {
        Vec3d open = Vec3d::Zero();
        Vec3d every = Vec3d::Zero();
        for (uint32 ray = 0; ray < OcclusionSetRays; ++ray) {
            const double radius = math::Sqrt(OcclusionNumber(state));
            const double angle = OcclusionNumber(state) * 2.0 * math::Pi<double>;
            const Vec3d direction =
                tangent * (radius * PlatformMath::Cos(angle)) +
                bitangent * (radius * PlatformMath::Sin(angle)) +
                surface.normal * math::Sqrt(math::Max(1.0 - radius * radius, 0.0));
            const RadiaSurfaceHit hit = TraceObjects(start, direction);
            const bool blocked = hit.found && hit.distance < reach;
            every = every + direction;
            open = open + (blocked ? Vec3d::Zero() : direction);
            misses += blocked ? 0u : 1u;
        }

        sum = sum + open * (1.0 / math::Max(every.Length(), 1.0e-4));
    }

    sum = sum * (1.0 / OcclusionRaySets);
    OcclusionAnswer answer;
    answer.share = static_cast<double>(misses) / (OcclusionRaySets * OcclusionSetRays);
    answer.open = sum.Length();
    answer.direction = sum.NormalizedOr(surface.normal);
    return answer;
}

// 가까운 화소가 모두 같은 면을 보는가다.
bool SeesOneFace(const OcclusionSetup& setup, const RadiaSurfaceHit& surface, uint32 column,
                 uint32 row) noexcept {
    for (int32 y = -OcclusionEdgePixels; y <= OcclusionEdgePixels; y += OcclusionEdgePixels) {
        for (int32 x = -OcclusionEdgePixels; x <= OcclusionEdgePixels; x += OcclusionEdgePixels) {
            const RadiaSurfaceHit other = TraceObjects(
                setup.view.cameraLocation, setup.rays.DirectionOf(static_cast<double>(column) + x,
                                                                  static_cast<double>(row) + y));
            if (!other.found || other.object != surface.object ||
                Dot(other.normal, surface.normal) < 0.99) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

Vec3d OcclusionTint(const Vec3d& diffuse, double open) noexcept {
    // Jimenez 2016의 다항식이다. 반사율은 0.5까지다.
    double values[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double albedo = math::Min(diffuse[axis], 0.5);
        const double a = 2.0404 * albedo - 0.3324;
        const double b = -4.7951 * albedo + 0.6417;
        const double c = 2.7552 * albedo + 0.6903;
        values[axis] = math::Max(open, ((open * a + b) * open + c) * open);
    }

    return Vec3d(values[0], values[1], values[2]);
}

void CheckRadiaOcclusion(const render::ViewDesc& view, const render::RadiaSettings& settings,
                         const Array<uint8>& gather, RadiaOcclusionCheckFn check) noexcept {
    const render::RadiaProbeLayout layout = render::MakeRadiaProbeLayout(
        settings.probe, view.post.radia.finalGatherQuality, view.renderSize);
    const Quatd rotation = view.cameraRotation.ToQuaternion();
    const OcclusionSetup setup{view,
                               RadiaCameraRays(view, view.renderSize),
                               rotation.RotateVector(Vec3d(0.0, 1.0, 0.0)),
                               rotation.RotateVector(Vec3d(0.0, 0.0, 1.0)),
                               rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                               2.0 * layout.tileSize,
                               settings.occlusion};
    const uint32 width = static_cast<uint32>(view.renderSize.x);
    const uint32 height = static_cast<uint32>(view.renderSize.y);
    const uint32 firstRow = height * radia_test::RadiaGatherImageOcclusionRow(view.renderPath);
    const render::RadiaRayTracingSettings& rayTracing = settings.rayTracing;
    const bool traced = rayTracing.enabled && rayTracing.shortRangeOcclusion;
    uint32 count = 0;
    uint32 wrong = 0;
    uint32 turned = 0;
    uint32 open = 0;
    uint32 corner = 0;
    double cornerValue = 0.0;
    double cornerAnswer = 0.0;
    double openValue = 0.0;
    double openAnswer = 0.0;
    bool strengths = true;
    for (uint32 row = OcclusionPixelStep / 2; row < height; row += OcclusionPixelStep) {
        for (uint32 column = OcclusionPixelStep / 2; column < width; column += OcclusionPixelStep) {
            const RadiaSurfaceHit hit =
                TraceObjects(view.cameraLocation, setup.rays.DirectionOf(column, row));
            if (!hit.found || !SeesOneFace(setup, hit, column, row)) {
                continue;
            }

            const usize index = static_cast<usize>(firstRow + row) * width + column;
            const Vec3d value = PixelColor(gather, index);
            const OcclusionAnswer answer =
                traced
                    ? TracedOcclusion(setup, hit, rayTracing.normalBias, row * width + column + 1)
                    : AverageOcclusion(setup, hit, Vec2d(column + 0.5, row + 0.5));
            const double length = value.Length();
            strengths = strengths && PixelAlpha(gather, index) == 1.0;
            ++count;
            wrong += math::Abs(length - answer.open) > OcclusionPixelTolerance ? 1u : 0u;
            turned +=
                Dot(value.NormalizedOr(hit.normal), answer.direction) < OcclusionDirectionCosine
                    ? 1u
                    : 0u;
            if (answer.share > OcclusionOpen) {
                ++open;
                openValue += length;
                openAnswer += answer.open;
            } else if (answer.share < OcclusionCorner) {
                ++corner;
                cornerValue += length;
                cornerAnswer += answer.open;
            }
        }
    }

    const double cornerMean = cornerValue / math::Max(corner, 1u);
    const double cornerExpected = cornerAnswer / math::Max(corner, 1u);
    const double openMean = openValue / math::Max(open, 1u);
    const double openExpected = openAnswer / math::Max(open, 1u);
    printf("        occlusion: %u pixels, %u wrong, %u turned; %u in corners %.3f (CPU %.3f), %u "
           "open %.3f (CPU %.3f)\n",
           count, wrong, turned, corner, cornerMean, cornerExpected, open, openMean, openExpected);
    check(strengths, "scene RG the occlusion carries its strength");
    check(corner > 15 && open > 100, "scene RG shows corners and open surfaces");
    check(wrong * OcclusionWrongShare <= count,
          "scene RG the short range occlusion is close to the CPU answer at most pixels");
    check(turned * OcclusionWrongShare <= count,
          "scene RG the open direction follows the CPU answer at most pixels");
    check(math::Abs(cornerMean - cornerExpected) <= OcclusionAverageTolerance,
          "scene RG corners are as dark as the CPU answer");
    check(math::Abs(openMean - openExpected) <= OcclusionAverageTolerance,
          "scene RG open surfaces stay unoccluded");
}

} // namespace sandbox
