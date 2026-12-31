#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeClosestCollector.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/BakeOccluderCollector.h>
#include <IgnisCore/Estimate/BakeRayQuery.h>
#include <IgnisCore/Estimate/BakeShadowCollector.h>
#include <IgnisCore/Estimate/BakeVisibleCollector.h>

#if ROCKS_ARCH_ARM64
#include <math.h>
#endif

namespace rocks::ignis::test {

// Embree robust 모드와 같은 식으로 모든 삼각형을 보는 질의다(Docs/Design/Ignis 14.10.13절). 광선을
// 인스턴스 공간으로 옮긴 뒤 Plücker 좌표로 판정하고, float 연산의 순서까지 같아 거리와 무게중심
// 좌표의 bit가 CpuRayScene과 같다. 가속 구조가 후보를 빠뜨리는지는 이 질의와 비교해 안다.
//
// 식의 근거: kernels/geometry/triangle_intersector_pluecker.h, common/math/linearspace3.h.
// 인스턴스 변환은 뒤집을 수 있어야 한다(납작한 인스턴스는 CpuRayScene이 다른 식을 쓴다).
class BakePlueckerQuery final : public BakeRayQuery {
public:
    // 할당에 실패하면 IsReady가 거짓이다.
    BakePlueckerQuery(const BakeTraceScene& trace, Allocator& allocator) noexcept
        : trace_(&trace), inverses_(allocator) {
        for (const BakeInstance& instance : trace.Scene().instances) {
            isReady_ = isReady_ &&
                       static_cast<bool>(inverses_.TryPushBack(InverseOf(instance.localToWorld)));
        }
    }

    bool IsReady() const noexcept {
        return isReady_;
    }

    BakeRayHit TraceClosest(const BakeRay& ray) const noexcept override {
        BakeClosestCollector collector(*trace_, ray);
        ForEach(ray, collector);
        return collector.Finish();
    }

    BakeShadow TraceShadow(const BakeRay& ray, BakeRayKind kind) const noexcept override {
        BakeShadowCollector collector(*trace_, ray, kind);
        ForEach(ray, collector);
        return collector.Finish();
    }

    float TraceOccluder(const BakeRay& ray) const noexcept override {
        BakeOccluderCollector collector(*trace_, ray);
        ForEach(ray, collector);
        return collector.Finish();
    }

    BakeRayHit TraceVisible(const BakeRay& ray,
                            const BakeRayCandidate* after) const noexcept override {
        BakeVisibleCollector collector(*trace_, ray, after);
        ForEach(ray, collector);
        return collector.Finish();
    }

private:
    // a × b + c다. Embree는 x64 SSE2에서 두 번, Arm64에서 한 번 반올림한다.
    static float MultiplyAdd(float a, float b, float c) noexcept {
#if ROCKS_ARCH_ARM64
        return ::fmaf(a, b, c);
#else
        return a * b + c;
#endif
    }

    static Vec3 CrossOf(const Vec3& a, const Vec3& b) noexcept {
        return Vec3(MultiplyAdd(a.y, b.z, -(a.z * b.y)), MultiplyAdd(a.z, b.x, -(a.x * b.z)),
                    MultiplyAdd(a.x, b.y, -(a.y * b.x)));
    }

    static float DotOf(const Vec3& a, const Vec3& b) noexcept {
        return MultiplyAdd(a.x, b.x, MultiplyAdd(a.y, b.y, a.z * b.z));
    }

    // 축 셋의 가중 합에 offset을 더한다.
    static Vec3 BlendAxes(const BakeTransform& transform, const Vec3& weights,
                          const Vec3& offset) noexcept {
        const auto blend = [&](float x, float y, float z, float start) noexcept {
            return MultiplyAdd(weights.x, x,
                               MultiplyAdd(weights.y, y, MultiplyAdd(weights.z, z, start)));
        };
        return Vec3(blend(transform.axisX.x, transform.axisY.x, transform.axisZ.x, offset.x),
                    blend(transform.axisX.y, transform.axisY.y, transform.axisZ.y, offset.y),
                    blend(transform.axisX.z, transform.axisY.z, transform.axisZ.z, offset.z));
    }

    static BakeTransform InverseOf(const BakeTransform& transform) noexcept {
        const Vec3 rowX = CrossOf(transform.axisY, transform.axisZ);
        const Vec3 rowY = CrossOf(transform.axisZ, transform.axisX);
        const Vec3 rowZ = CrossOf(transform.axisX, transform.axisY);
        const float determinant =
            transform.axisX.x * rowX.x + transform.axisX.y * rowX.y + transform.axisX.z * rowX.z;
        BakeTransform out;
        out.axisX = Vec3(rowX.x / determinant, rowY.x / determinant, rowZ.x / determinant);
        out.axisY = Vec3(rowX.y / determinant, rowY.y / determinant, rowZ.y / determinant);
        out.axisZ = Vec3(rowX.z / determinant, rowY.z / determinant, rowZ.z / determinant);
        // 이동만은 Arm64에서도 두 번 반올림한다. Embree가 local2world를 Vec3fx로 들고, Vec3fx의
        // madd는 Arm64에서 FMA를 쓰지 않는다(common/math/vec3fa.h). 외적은 vfloat4라 FMA다.
        const Vec3& t = transform.translation;
        const auto blend = [&](float x, float y, float z) noexcept {
            return t.x * x + (t.y * y + t.z * z);
        };
        out.translation = -Vec3(blend(out.axisX.x, out.axisY.x, out.axisZ.x),
                                blend(out.axisX.y, out.axisY.y, out.axisZ.y),
                                blend(out.axisX.z, out.axisY.z, out.axisZ.z));
        return out;
    }

    // 이웃한 두 변의 외적 a × b와 b × c 가운데 반올림 오차가 작은 쪽의 한 성분이다. u·v는 그 성분을
    // 만드는 두 축이다.
    static float StableNormal(float aU, float aV, float bU, float bV, float cU, float cV) noexcept {
        const float ab = aV * bU;
        const float bc = bV * cU;
        return math::Abs(ab) < math::Abs(bc) ? MultiplyAdd(aU, bV, -ab) : MultiplyAdd(bU, cV, -bc);
    }

    template <class Collector>
    void ForEach(const BakeRay& ray, Collector& collector) const noexcept {
        const BakeScene& scene = trace_->Scene();
        for (usize index = 0; index < scene.instances.Size(); ++index) {
            const BakeInstance& instance = scene.instances[index];
            if (!HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow) &&
                !HasBakeInstanceFlag(instance, BakeInstanceFlags::SkyCapture)) {
                continue;
            }

            const BakeMesh& mesh = scene.meshes[instance.mesh];
            const Vec3 origin =
                BlendAxes(inverses_[index], ray.origin, inverses_[index].translation);
            const Vec3 direction = BlendAxes(inverses_[index], ray.direction, Vec3());
            BakeRayCandidate candidate;
            candidate.instance = static_cast<uint32>(index);
            const uint32 triangles = static_cast<uint32>(mesh.indices.Size() / 3);
            for (candidate.triangle = 0; candidate.triangle < triangles; ++candidate.triangle) {
                if (Intersect(mesh, origin, direction, ray.maxDistance, candidate)) {
                    (void)collector.Add(candidate);
                }
            }
        }
    }

    static bool Intersect(const BakeMesh& mesh, const Vec3& origin, const Vec3& direction,
                          float maxDistance, BakeRayCandidate& candidate) noexcept {
        // Embree min_rcp_input이다. 이보다 작은 합은 나누지 않는다.
        constexpr float MinimumSum = 1.0e-18f;
        constexpr float MachineEpsilon = 1.0f / 8388608.0f;
        const usize first = static_cast<usize>(candidate.triangle) * 3;
        const Vec3 a = mesh.positions[mesh.indices[first]] - origin;
        const Vec3 b = mesh.positions[mesh.indices[first + 1]] - origin;
        const Vec3 c = mesh.positions[mesh.indices[first + 2]] - origin;
        const Vec3 edgeA = c - a;
        const Vec3 edgeB = a - b;
        const Vec3 edgeC = b - c;
        const float u = DotOf(CrossOf(edgeA, c + a), direction);
        const float v = DotOf(CrossOf(edgeB, a + b), direction);
        const float w = DotOf(CrossOf(edgeC, b + c), direction);
        const float sum = u + v + w;
        const float slack = MachineEpsilon * math::Abs(sum);
        if (math::Min(math::Min(u, v), w) < -slack && math::Max(math::Max(u, v), w) > slack) {
            return false;
        }

        const Vec3 normal(StableNormal(edgeA.y, edgeA.z, edgeB.y, edgeB.z, edgeC.y, edgeC.z),
                          StableNormal(edgeA.z, edgeA.x, edgeB.z, edgeB.x, edgeC.z, edgeC.x),
                          StableNormal(edgeA.x, edgeA.y, edgeB.x, edgeB.y, edgeC.x, edgeC.y));
        const float halfDenominator = DotOf(normal, direction);
        const float denominator = halfDenominator + halfDenominator;
        if (denominator == 0.0f) {
            return false;
        }

        const float halfNumerator = DotOf(a, normal);
        const float distance = (1.0f / denominator) * (halfNumerator + halfNumerator);
        if (!(distance >= 0.0f && distance <= maxDistance)) {
            return false;
        }

        const float scale = math::Abs(sum) < MinimumSum ? 0.0f : 1.0f / sum;
        candidate.distance = distance;
        candidate.weightB = math::Min(u * scale, 1.0f);
        candidate.weightC = math::Min(v * scale, 1.0f);
        return true;
    }

    const BakeTraceScene* trace_;
    Array<BakeTransform> inverses_;
    bool isReady_ = true;
};

} // namespace rocks::ignis::test
