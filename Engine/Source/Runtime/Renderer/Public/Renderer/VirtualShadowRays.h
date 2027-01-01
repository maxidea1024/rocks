#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowProjection.h>

// 가상 그림자 맵 안의 광선(Docs/Design/VirtualShadows 10.2절, 10.4절)의 CPU 쪽 식이다. 셰이더 쪽은
// VirtualShadow/VirtualShadowRays.rsh이고 계산만 double이다. 풀과 표 대신 부르는 쪽이 준 함수가
// 페이지와 texel의 깊이를 답한다. 단위 시험은 식으로 정한 표면을 주어 그림자의 정의와 견주고, GPU
// 시험은 GPU에 올린 것과 같은 값을 주어 GPU의 결과와 견준다. 엔진은 부르지 않는다.
//
// 지역 광원은 VirtualShadowLocalRays.h에 있다.
//
// 사용 예:
//   const DirectionalRays<Scene> rays(levels, bias, false, scene);
//   const Answer shadow = rays.Trace(toLight, sinRadius, query);
namespace rocks::render::virtual_shadow_rays {

// 광선의 상수다. 뜻은 셰이더의 같은 이름과 같다.
inline constexpr double Tolerance = 1.05;
inline constexpr double DirectionalRayScale = 1.5;
inline constexpr double MaxExtrapolation = 5.0;
inline constexpr double MaxDitherSlope = 0.05;
inline constexpr double GoldenStep = 0.61803398875;
inline constexpr double SlopeBiasScale = 2.0;
inline constexpr double MinSlopeDivisor = 1.0e-6;

// 맵과 페이지의 한 변(texel)이다. Shared/VirtualShadowLayout.h의 값과 같다.
inline constexpr double MapTexels = 16384.0;
inline constexpr int32 PageTexels = 128;

// 페이지를 읽을 단계다. coarser가 0이면 물은 단계에 있다.
struct Page {
    bool found = false;
    uint32 coarser = 0;
};

struct Query {
    // 광선이 떠나는 점(세계, cm)이다.
    Vec3d position;
    Vec3d normal{0.0, 0.0, 1.0};
    // 카메라에서 화면의 표면까지의 거리(cm)다. 방향광의 단계와 광선의 길이를 정한다. position은
    // 표면을 법선 쪽으로 민 점이라, 그 거리로 고르면 화소가 요청한 단계와 어긋날 수 있다.
    double surfaceDistance = 0.0;
    double push = 0.0;
    // 화면 화소 하나가 그 점에서 덮는 폭(cm)이다. 지역 광원만 쓴다.
    double pixelSize = 1.0;
    Vec2d lightNoise{0.5, 0.5};
    Vec2d texelNoise{0.5, 0.5};
    double stepNoise = 0.5;
    uint32 rays = 7;
    uint32 samples = 8;
};

struct Answer {
    // 막히지 않은 광선의 비율이다.
    double visibility = 1.0;
    // 막은 물체까지의 거리(cm)의 평균이다. 막히지 않았으면 0이다.
    double distance = 0.0;
};

// 광선 하나의 결과다.
struct RayOutcome {
    bool blocked = false;
    double distance = 0.0;
};

inline double Fraction(double value) noexcept {
    return value - platform::PlatformMath::Floor(value);
}

// index째 R2 수열이다.
inline Vec2d R2(uint32 index) noexcept {
    constexpr double Fixed = 1.0 / 4294967296.0;
    const uint32 x = 0x80000000u + index * 3242174889u;
    const uint32 y = 0x80000000u + index * 2447445414u;
    // 셰이더는 위쪽 24 bit만 쓴다.
    return Vec2d(static_cast<double>(x & ~0xFFu) * Fixed, static_cast<double>(y & ~0xFFu) * Fixed);
}

inline Vec2d SquareToDisk(const Vec2d& square) noexcept {
    constexpr double QuarterPi = 0.78539816339744830962;
    const double x = square.x * 2.0 - 1.0;
    const double y = square.y * 2.0 - 1.0;
    const bool wide = math::Abs(x) > math::Abs(y);
    const double radius = wide ? x : y;
    const double angle =
        wide ? QuarterPi * (y / x) : 2.0 * QuarterPi - QuarterPi * (x / (y == 0.0 ? 1.0 : y));
    return Vec2d(radius * math::Cos(angle), radius * math::Sin(angle));
}

inline void MakeBasis(const Vec3d& n, Vec3d& tangent, Vec3d& bitangent) noexcept {
    const double sign = n.z < 0.0 ? -1.0 : 1.0;
    const double a = -1.0 / (sign + n.z);
    const double b = n.x * n.y * a;
    tangent = Vec3d(1.0 + sign * n.x * n.x * a, sign * b, -sign * n.x);
    bitangent = Vec3d(b, sign + n.y * n.y * a, -n.y);
}

// 광선 위 한 자리에서 읽은 것이다.
struct RayStep {
    // 광선의 깊이와 저장된 깊이다. 비었으면 아주 먼 깊이다.
    double reference = 0.0;
    double stored = 0.0;
    // 가려진 뒤를 이어 볼 때의 기울기 한도다.
    double slopeLimit = 0.0;
    // 다른 맵으로 옮겨 왔다. 앞의 기울기를 쓰지 않는다.
    bool moved = false;
};

// 광선 하나를 먼 곳에서 표면 쪽으로 따라간다. 막혔으면 참이고 hitDepth에 막은 깊이를 적는다.
//
// load(time, step)은 광선의 time 자리(시작이 0, 끝이 1)를 읽는다. 읽을 페이지가 없으면 거짓이다.
// 거짓이어도 step.moved와 slopeLimit는 채운다.
template <typename Load>
bool FollowRay(const Load& load, uint32 samples, double noise, double& hitDepth) noexcept {
    bool hasSurface = false;
    double surfaceDepth = 0.0;
    double surfaceTime = 0.0;
    double slope = 0.0;
    double previous = 0.0;
    for (uint32 index = 0; index <= samples; ++index) {
        double time = 0.0;
        if (index < samples) {
            const double remaining =
                1.0 - (static_cast<double>(index + 1) - noise) / static_cast<double>(samples);
            time = remaining * remaining;
        }

        RayStep step;
        const bool found = load(time, step);
        if (step.moved) {
            slope = step.slopeLimit;
        }

        if (!found) {
            continue;
        }

        if (!hasSurface) {
            hasSurface = true;
            surfaceDepth = step.stored;
            surfaceTime = time;
            if (step.stored > step.reference) {
                hitDepth = step.stored;
                return true;
            }
        } else {
            const double tolerance = math::Abs(step.reference - previous) * Tolerance;
            double compared = step.stored;
            if (step.stored - step.reference > tolerance) {
                compared = surfaceDepth + slope * (time - surfaceTime);
            } else if (step.stored != surfaceDepth) {
                slope = math::Clamp((step.stored - surfaceDepth) / (time - surfaceTime),
                                    -step.slopeLimit, step.slopeLimit);
                surfaceDepth = step.stored;
                surfaceTime = time;
            }

            const double behind = compared - step.reference;
            if (behind > 0.0 && behind < tolerance) {
                hitDepth = compared;
                return true;
            }
        }

        previous = step.reference;
    }

    return false;
}

// 방향광의 맵들이다. levels는 또렷한 단계부터이고 이어져 있다.
//
// Source는 다음 둘을 가진다:
//   Page FindPage(uint32 step, const IntVec2& page) const;   // 그 단계의 페이지가 어디 있는가
//   double LoadDepth(uint32 step, const IntVec2& texel) const; // 저장된 깊이(비었으면 0)
template <typename Source>
class DirectionalRays {
public:
    // bias는 단계를 고르는 치우침(VirtualShadowClipmapBias, 직교 화면이면 화소 크기에 맞는
    // 단계)이다.
    DirectionalRays(Span<const VirtualShadowClipmapLevel> levels, double bias, bool orthographic,
                    const Source& source) noexcept
        : levels_(levels), bias_(bias), orthographic_(orthographic), source_(source) {
    }

    // toLight는 빛이 오는 쪽, sinRadius는 광원의 각반지름의 sin이다. 일찍 끝내기는 하지 않는다.
    // outcomes가 비어 있지 않으면 광선마다의 결과를 적는다(크기는 query.rays 이상). 맵 밖이면 적지
    // 않는다.
    Answer Trace(const Vec3d& toLight, double sinRadius, const Query& query,
                 Span<RayOutcome> outcomes = {}) const noexcept {
        Answer answer;
        const double distance = query.surfaceDistance;
        uint32 step = StepAt(distance);
        Vec3d anchor = Project(step, query.position);
        if (!Inside(anchor)) {
            return answer;
        }

        const Page start = source_.FindPage(step, PageOf(anchor));
        if (start.found && start.coarser > 0) {
            step += start.coarser;
            anchor = Project(step, query.position);
        }

        const VirtualShadowProjection& projection = levels_[step].projection;
        const double depthScale = DepthScale(step);
        const double level = static_cast<double>(levels_[step].level);
        const double width =
            platform::PlatformMath::Pow(2.0, bias_ - level) * (orthographic_ ? 1.0 : distance);
        const Vec2d slope = SlopeOf(projection, depthScale, query.normal);
        Vec3d tangent;
        Vec3d bitangent;
        MakeBasis(toLight, tangent, bitangent);
        uint32 misses = 0;
        double distanceSum = 0.0;
        for (uint32 index = 0; index < query.rays; ++index) {
            const Vec2d turn = R2(index);
            const Vec2d disk = SquareToDisk(Vec2d(Fraction(query.lightNoise.x + turn.x),
                                                  Fraction(query.lightNoise.y + turn.y))) *
                               sinRadius;
            Vec3d direction = toLight + tangent * disk.x + bitangent * disk.y;
            direction = direction * (1.0 / direction.Length());
            const Vec3d from = Project(step, query.position + direction * query.push);
            const Vec3d to = Project(
                step, query.position + direction * (query.push + DirectionalRayScale * distance));
            const Vec2d offset((Fraction(query.texelNoise.x + turn.x) - 0.5) * width,
                               (Fraction(query.texelNoise.y + turn.y) - 0.5) * width);
            const double rise = math::Max(slope.x * offset.x + slope.y * offset.y, 0.0);
            const double lift = math::Max(SlopeBiasScale * rise - query.push * depthScale, 0.0);
            const Vec3d begin(from.x + offset.x, from.y + offset.y, from.z + lift);
            double hitDepth = 0.0;
            RayOutcome outcome;
            if (TraceOne(step, anchor, query.position, begin, to - from,
                         Fraction(query.stepNoise + static_cast<double>(index) * GoldenStep),
                         query.samples, hitDepth)) {
                outcome.blocked = true;
                outcome.distance = math::Max(hitDepth - begin.z, 0.0) / depthScale;
                distanceSum += outcome.distance;
            } else {
                ++misses;
            }

            if (index < outcomes.Size()) {
                outcomes[index] = outcome;
            }
        }

        answer.visibility = static_cast<double>(misses) / static_cast<double>(query.rays);
        answer.distance = distanceSum / static_cast<double>(math::Max(query.rays - misses, 1u));
        return answer;
    }

    // (texel, 깊이)다.
    Vec3d Project(uint32 step, const Vec3d& point) const noexcept {
        const Vec4d clip = VirtualShadowClipOf(levels_[step].projection, point);
        const Vec2d texel = VirtualShadowTexelOf(clip);
        return Vec3d(texel.x, texel.y, clip.z);
    }

    // 맵의 깊이를 cm로 바꾸는 배율이다.
    double DepthScale(uint32 step) const noexcept {
        return 0.5 / levels_[step].projection.depthRange;
    }

    uint32 StepAt(double distance) const noexcept {
        const double range = platform::PlatformMath::Log2(math::Max(distance, 1.0e-9));
        const double level = orthographic_ ? math::Max(platform::PlatformMath::Floor(bias_),
                                                       platform::PlatformMath::Floor(range))
                                           : platform::PlatformMath::Floor(range + bias_);
        const double last = static_cast<double>(levels_.Size() - 1);
        return static_cast<uint32>(
            math::Clamp(level - static_cast<double>(levels_[0].level), 0.0, last));
    }

    // 광선 위 한 자리(시작한 단계의 texel)에서 저장된 깊이를 시작한 단계의 깊이로 읽는다.
    bool Load(uint32 step, const Vec3d& anchor, const Vec3d& anchorPosition, const Vec2d& texel,
              double& depth) const noexcept {
        if (texel.x < 0.0 || texel.y < 0.0 || texel.x >= MapTexels || texel.y >= MapTexels) {
            return false;
        }

        const IntVec2 page(static_cast<int32>(texel.x) / PageTexels,
                           static_cast<int32>(texel.y) / PageTexels);
        const Page found = source_.FindPage(step, page);
        if (!found.found) {
            return false;
        }

        if (found.coarser == 0) {
            depth = source_.LoadDepth(
                step, IntVec2(static_cast<int32>(texel.x), static_cast<int32>(texel.y)));
            return true;
        }

        const uint32 coarse = step + found.coarser;
        const double shrink = 1.0 / static_cast<double>(1u << found.coarser);
        const Vec3d moved = Project(coarse, anchorPosition);
        const Vec2d place(moved.x + (texel.x - anchor.x) * shrink,
                          moved.y + (texel.y - anchor.y) * shrink);
        const Vec2d center(place.x + ((page.x + 0.5) * PageTexels - texel.x) * shrink,
                           place.y + ((page.y + 0.5) * PageTexels - texel.y) * shrink);
        const double stored = source_.LoadDepth(
            coarse, IntVec2(TexelInPage(place.x, center.x), TexelInPage(place.y, center.y)));
        depth = anchor.z + (stored - moved.z) * (DepthScale(step) / DepthScale(coarse));
        return true;
    }

private:
    static bool Inside(const Vec3d& place) noexcept {
        return place.x >= 0.0 && place.y >= 0.0 && place.x < MapTexels && place.y < MapTexels;
    }

    static IntVec2 PageOf(const Vec3d& place) noexcept {
        return IntVec2(static_cast<int32>(place.x) / PageTexels,
                       static_cast<int32>(place.y) / PageTexels);
    }

    // place의 texel을 center가 있는 페이지 안으로 자른다.
    static int32 TexelInPage(double place, double center) noexcept {
        const int32 first = static_cast<int32>(center) / PageTexels * PageTexels;
        const double local = math::Clamp(place - static_cast<double>(first), 0.0,
                                         static_cast<double>(PageTexels - 1));
        return first + static_cast<int32>(local);
    }

    // 표면 위에서 texel 하나를 옮길 때 깊이가 바뀌는 양이다.
    static Vec2d SlopeOf(const VirtualShadowProjection& projection, double depthScale,
                         const Vec3d& normal) noexcept {
        // 깊이는 빛이 나아가는 쪽으로 작아진다.
        double divisor = -Dot(normal, projection.axisZ);
        if (math::Abs(divisor) < MinSlopeDivisor) {
            divisor = divisor < 0.0 ? -MinSlopeDivisor : MinSlopeDivisor;
        }

        const double texel = 2.0 / (projection.scale * MapTexels);
        const double limit = MaxDitherSlope / MapTexels;
        const double x = -Dot(normal, projection.axisX) * depthScale / divisor * texel;
        const double y = Dot(normal, projection.axisY) * depthScale / divisor * texel;
        return Vec2d(math::Clamp(x, -limit, limit), math::Clamp(y, -limit, limit));
    }

    bool TraceOne(uint32 step, const Vec3d& anchor, const Vec3d& anchorPosition, const Vec3d& begin,
                  const Vec3d& along, double noise, uint32 samples,
                  double& hitDepth) const noexcept {
        const auto load = [&](double time, RayStep& found) noexcept {
            const Vec3d place = begin + along * time;
            found.reference = place.z;
            found.slopeLimit = MaxExtrapolation * DepthScale(step);
            return Load(step, anchor, anchorPosition, Vec2d(place.x, place.y), found.stored);
        };
        return FollowRay(load, samples, noise, hitDepth);
    }

    Span<const VirtualShadowClipmapLevel> levels_;
    double bias_;
    bool orthographic_;
    const Source& source_;
};

} // namespace rocks::render::virtual_shadow_rays
