#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowRays.h>

namespace rocks::render::virtual_shadow_rays {

// 지역 광원의 광선에만 쓰는 상수다. 뜻은 셰이더의 같은 이름과 같다.
inline constexpr double LocalRayScale = 0.75;
inline constexpr double LocalRayStretch = 1.5;
// 광원에서 본 광선의 각을 0.03 rad쯤으로 묶는 cot(0.03)이다.
inline constexpr double LocalRayCotangent = 33.3233327;
inline constexpr double MaxLocalSinRadius = 0.999;
inline constexpr double LocalExtrapolation = 0.05;
inline constexpr double MaxLocalSlopeBias = 50.0;
inline constexpr double MinLocalResolution = 0.1;
inline constexpr int32 LocalMipCount = 8;

// 지역 광원(spot, point, rect)의 맵 안의 광선이다(Docs/Design/VirtualShadows 10.4절). 방향광은
// VirtualShadowRays.h에 있고, 쓰임새도 같다: 단위 시험과 GPU 시험이 부르고 엔진은 부르지 않는다.
//
// Source는 다음 둘을 가진다:
//   Page FindPage(uint32 face, uint32 mip, const IntVec2& page) const;   // coarser는 mip의 수다
//   double LoadDepth(uint32 face, uint32 mip, const IntVec2& texel) const; // 비었으면 0
//
// 사용 예:
//   const LocalRays<Scene> rays(faces, firstMip, bias, scene);
//   const Answer shadow = rays.Trace(sourceRadius, query);
template <typename Source>
class LocalRays {
public:
    // faces는 광원의 맵들(spot은 하나, point와 rect는 PointShadowFace의 차례로 여섯)이고,
    // firstMip과 bias는 맵 자료의 값이다.
    LocalRays(Span<const VirtualShadowProjection> faces, uint32 firstMip, double bias,
              const Source& source) noexcept
        : faces_(faces), firstMip_(firstMip), bias_(bias), source_(source) {
    }

    // sourceRadius는 광원의 반지름(cm)이다. 일찍 끝내기는 하지 않는다. outcomes가 비어 있지 않으면
    // 광선마다의 결과를 적는다(크기는 query.rays 이상).
    Answer Trace(double sourceRadius, const Query& query,
                 Span<RayOutcome> outcomes = {}) const noexcept {
        Answer answer;
        const Vec3d local = query.position - faces_[0].origin;
        const double distance = local.Length();
        const VirtualShadowProjection& home = faces_[FaceOf(local)];
        const Vec4d homeClip = VirtualShadowClipOf(home, query.position);
        if (homeClip.w < home.nearZ) {
            return answer;
        }

        const uint32 mip = MipAt(home, homeClip.w, query.pixelSize);
        const double resolution = math::Max(
            MinLocalResolution, 0.5 * query.pixelSize * platform::PlatformMath::Pow(2.0, bias_));
        const Vec3d axis = local * (-1.0 / distance);
        const double sinRadius = math::Min(sourceRadius / distance, MaxLocalSinRadius);
        Vec3d tangent;
        Vec3d bitangent;
        MakeBasis(axis, tangent, bitangent);
        const double facing = Divisor(Dot(query.normal, axis));
        const Vec2d slope(-Dot(query.normal, tangent) / facing,
                          -Dot(query.normal, bitangent) / facing);
        const uint32 samples = sourceRadius > 0.0 ? query.samples : 0;
        uint32 misses = 0;
        double distanceSum = 0.0;
        for (uint32 index = 0; index < query.rays; ++index) {
            const Vec2d turn = R2(index);
            const Vec2d disk = SquareToDisk(Vec2d(Fraction(query.lightNoise.x + turn.x),
                                                  Fraction(query.lightNoise.y + turn.y))) *
                               sinRadius;
            const double sine2 = disk.x * disk.x + disk.y * disk.y;
            const double cosine = math::Sqrt(1.0 - sine2);
            const Vec3d direction = tangent * disk.x + bitangent * disk.y + axis * cosine;
            const Vec2d offset((Fraction(query.texelNoise.x + turn.x) - 0.5) * 2.0 * resolution,
                               (Fraction(query.texelNoise.y + turn.y) - 0.5) * 2.0 * resolution);
            const double rise = math::Max(slope.x * offset.x + slope.y * offset.y, 0.0);
            const double lift =
                math::Min(SlopeBiasScale * rise,
                          math::Min(MaxLocalSlopeBias * 2.0 * resolution, 0.5 * distance));
            const Vec3d begin =
                query.position + tangent * offset.x + bitangent * offset.y + axis * lift;
            const double reach = RayLength(distance, cosine, math::Sqrt(sine2));
            const Vec3d from = begin + direction * math::Min(query.push, reach);
            const Vec3d to = begin + direction * reach;
            RayOutcome outcome;
            if (TraceOne(from, to, mip, query.normal, query.position, resolution, samples,
                         Fraction(query.stepNoise + static_cast<double>(index) * GoldenStep),
                         outcome.distance)) {
                outcome.blocked = true;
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

    // 광원의 반대쪽으로 갈수록 그림자 맵으로 어림한 광선이 휜다. 광원에서 본 각이 작게 남도록
    // 줄인다.
    static double RayLength(double distance, double cosine, double sine) noexcept {
        const double stretch = LocalRayStretch / (cosine + LocalRayCotangent * sine);
        return distance * LocalRayScale * math::Min(stretch, 1.0);
    }

    // 광원에서 본 방향이 속한 맵이다. spot은 늘 0이다.
    uint32 FaceOf(const Vec3d& fromLight) const noexcept {
        if (faces_.Size() == 1) {
            return 0;
        }

        const double x = math::Abs(fromLight.x);
        const double y = math::Abs(fromLight.y);
        const double z = math::Abs(fromLight.z);
        if (x >= y && x >= z) {
            return fromLight.x > 0.0 ? 1 : 0;
        }

        return y >= z ? (fromLight.y > 0.0 ? 3 : 2) : (fromLight.z > 0.0 ? 5 : 4);
    }

    // 깊이 w에서 화소의 폭에 맞는 mip이다.
    uint32 MipAt(const VirtualShadowProjection& face, double w, double pixelSize) const noexcept {
        const double texel = 2.0 / (face.scale * MapTexels) * w;
        const double mip = platform::PlatformMath::Floor(
            platform::PlatformMath::Log2(math::Max(pixelSize / texel, 1.0e-9)) + bias_);
        return static_cast<uint32>(math::Clamp(mip, static_cast<double>(firstMip_),
                                               static_cast<double>(LocalMipCount - 1)));
    }

    // mip 0의 texel 자리에서 저장된 깊이를 읽는다. readMip은 읽은 페이지의 mip이다.
    bool Load(uint32 face, uint32 mip, const Vec2d& texel, double& depth,
              uint32& readMip) const noexcept {
        if (texel.x < 0.0 || texel.y < 0.0 || texel.x >= MapTexels || texel.y >= MapTexels) {
            return false;
        }

        const IntVec2 page((static_cast<int32>(texel.x) / PageTexels) >> mip,
                           (static_cast<int32>(texel.y) / PageTexels) >> mip);
        const Page found = source_.FindPage(face, mip, page);
        if (!found.found) {
            return false;
        }

        readMip = mip + found.coarser;
        const double shrink = 1.0 / static_cast<double>(1u << readMip);
        depth = source_.LoadDepth(
            face, readMip,
            IntVec2(static_cast<int32>(texel.x * shrink), static_cast<int32>(texel.y * shrink)));
        return true;
    }

private:
    // 광선 하나를 맵 하나에 옮긴 것이다. 자리는 (mip 0의 texel, 깊이)다.
    struct Path {
        uint32 face = 0;
        Vec3d start;
        Vec3d along;
    };

    static double Divisor(double value) noexcept {
        if (math::Abs(value) >= MinSlopeDivisor) {
            return value;
        }

        return value < 0.0 ? -MinSlopeDivisor : MinSlopeDivisor;
    }

    static Vec3d PlaceOf(const Vec4d& clip) noexcept {
        const Vec2d texel = VirtualShadowTexelOf(clip);
        return Vec3d(texel.x, texel.y, clip.z / clip.w);
    }

    static Path MakePath(uint32 face, const Vec4d& from, const Vec4d& to, double share) noexcept {
        Path path;
        path.face = face;
        path.start = PlaceOf(from);
        path.along = PlaceOf(from + (to - from) * share) - path.start;
        return path;
    }

    // 표면 위에서, 시작점이 읽는 texel의 가운데까지 깊이가 바뀌는 만큼이다.
    double SlopeBias(const Path& path, uint32 mip, const Vec3d& normal, const Vec3d& position,
                     double limit) const noexcept {
        double depth = 0.0;
        uint32 readMip = 0;
        if (!Load(path.face, mip, Vec2d(path.start.x, path.start.y), depth, readMip)) {
            return 0.0;
        }

        const VirtualShadowProjection& face = faces_[path.face];
        const double divisor = Divisor(Dot(normal, position - face.origin));
        // 깊이는 가까운 면 ÷ w이고, 면 위에서 1 ÷ w는 ndc의 일차식이다.
        const double texel = 2.0 * static_cast<double>(1u << readMip) / MapTexels;
        const double x = Dot(normal, face.axisX) / face.scale * face.nearZ / divisor * texel;
        const double y = -Dot(normal, face.axisY) / face.scale * face.nearZ / divisor * texel;
        const double shrink = 1.0 / static_cast<double>(1u << readMip);
        const double moveX = 0.5 - Fraction(path.start.x * shrink);
        const double moveY = 0.5 - Fraction(path.start.y * shrink);
        return math::Min(SlopeBiasScale * math::Max(x * moveX + y * moveY, 0.0), limit);
    }

    bool TraceOne(const Vec3d& from, const Vec3d& to, uint32 mip, const Vec3d& normal,
                  const Vec3d& position, double resolution, uint32 samples, double noise,
                  double& hitDistance) const noexcept {
        const Vec3d& light = faces_[0].origin;
        const uint32 nearFace = FaceOf(from - light);
        const uint32 farFace = FaceOf(to - light);
        const double nearZ = faces_[nearFace].nearZ;
        const Vec4d fromClip = VirtualShadowClipOf(faces_[nearFace], from);
        const Vec4d toClip = VirtualShadowClipOf(faces_[nearFace], to);
        if (fromClip.w < nearZ) {
            return false;
        }

        // 광선의 끝이 맵의 가까운 면을 넘지 않게 줄인다. 두 맵을 같은 걸음으로 따라가야 하므로 함께
        // 줄인다.
        double share = KeptShare(fromClip.w, toClip.w, nearZ);
        const Vec4d farFromClip = VirtualShadowClipOf(faces_[farFace], from);
        const Vec4d farToClip = VirtualShadowClipOf(faces_[farFace], to);
        const bool crosses = farFace != nearFace && farFromClip.w >= nearZ;
        if (crosses) {
            share = math::Min(share, KeptShare(farFromClip.w, farToClip.w, nearZ));
        }

        Path home = MakePath(nearFace, fromClip, toClip, share);
        if (faces_.Size() == 1) {
            // 흩뜨린 시작점은 원뿔의 가장자리를 조금 넘을 수 있다.
            home.start.x = math::Clamp(home.start.x, 0.0, MapTexels - 1.0);
            home.start.y = math::Clamp(home.start.y, 0.0, MapTexels - 1.0);
        }

        const double away = (position - light).Length();
        const double bias = SlopeBias(home, mip, normal, position,
                                      MaxLocalSlopeBias * resolution * nearZ / (away * away));
        home.start.z += bias;
        Path path = home;
        bool inFarFace = crosses;
        if (crosses) {
            path = MakePath(farFace, farFromClip, farToClip, share);
            path.start.z += bias;
        }

        const auto load = [&](double time, RayStep& step) noexcept {
            uint32 readMip = 0;
            bool found = ReadPath(path, mip, time, step, readMip);
            if (!found && inFarFace) {
                inFarFace = false;
                path = home;
                step.moved = true;
                found = ReadPath(path, mip, time, step, readMip);
            }

            return found;
        };
        double hitDepth = 0.0;
        if (!FollowRay(load, samples, noise, hitDepth)) {
            return false;
        }

        // 두 깊이의 비가 광원에서 잰 거리의 비다.
        hitDistance = (from - light).Length() * math::Max(1.0 - path.start.z / hitDepth, 0.0);
        return true;
    }

    static double KeptShare(double from, double to, double nearZ) noexcept {
        return to < nearZ ? (from - nearZ) / (from - to) : 1.0;
    }

    bool ReadPath(const Path& path, uint32 mip, double time, RayStep& step,
                  uint32& readMip) const noexcept {
        const Vec3d place = path.start + path.along * time;
        step.reference = place.z;
        // 광원에 가까운 큰 면에서는 광선이 맵의 축으로는 멀어질 수 있다. 한도는 크기만 쓴다.
        step.slopeLimit = LocalExtrapolation * math::Abs(path.along.z);
        return Load(path.face, mip, Vec2d(place.x, place.y), step.stored, readMip);
    }

    Span<const VirtualShadowProjection> faces_;
    uint32 firstMip_;
    double bias_;
    const Source& source_;
};

} // namespace rocks::render::virtual_shadow_rays
