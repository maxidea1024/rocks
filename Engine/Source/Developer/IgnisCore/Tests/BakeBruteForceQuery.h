#pragma once

#include <IgnisCore/Estimate/BakeClosestCollector.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/BakeOccluderCollector.h>
#include <IgnisCore/Estimate/BakeRayQuery.h>
#include <IgnisCore/Estimate/BakeShadowCollector.h>
#include <IgnisCore/Estimate/BakeVisibleCollector.h>

namespace rocks::ignis::test {

// 모든 삼각형을 차례로 보는 질의다. 가속 구조 없이 추정식과 광선 규칙만 시험한다. isReversed면
// 거꾸로 돌아, 후보가 오는 순서가 결과를 바꾸지 않는지 볼 수 있다.
class BakeBruteForceQuery final : public BakeRayQuery {
public:
    explicit BakeBruteForceQuery(const BakeTraceScene& trace, bool isReversed = false) noexcept
        : trace_(&trace), isReversed_(isReversed) {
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
    template <class Collector>
    void ForEach(const BakeRay& ray, Collector& collector) const noexcept {
        const BakeScene& scene = trace_->Scene();
        const uint32 count = static_cast<uint32>(scene.instances.Size());
        for (uint32 step = 0; step < count; ++step) {
            const uint32 instance = isReversed_ ? count - 1 - step : step;
            const BakeMesh& mesh = scene.meshes[scene.instances[instance].mesh];
            const uint32 triangles = static_cast<uint32>(mesh.indices.Size() / 3);
            for (uint32 order = 0; order < triangles; ++order) {
                BakeRayCandidate candidate;
                candidate.instance = instance;
                candidate.triangle = isReversed_ ? triangles - 1 - order : order;
                if (Intersect(ray, candidate)) {
                    (void)collector.Add(candidate);
                }
            }
        }
    }

    // Möller–Trumbore 교차다(double).
    bool Intersect(const BakeRay& ray, BakeRayCandidate& candidate) const noexcept {
        const BakeInstance& instance = trace_->Scene().instances[candidate.instance];
        const BakeMesh& mesh = trace_->Scene().meshes[instance.mesh];
        const usize first = static_cast<usize>(candidate.triangle) * 3;
        const auto corner = [&](usize index) noexcept {
            return Vec3d(TransformBakePoint(instance.localToWorld,
                                            mesh.positions[mesh.indices[first + index]]));
        };
        const Vec3d a = corner(0);
        const Vec3d edgeB = corner(1) - a;
        const Vec3d edgeC = corner(2) - a;
        const Vec3d direction(ray.direction);
        const Vec3d p = Cross(direction, edgeC);
        const double determinant = Dot(edgeB, p);
        if (determinant == 0.0) {
            return false;
        }

        const Vec3d s = Vec3d(ray.origin) - a;
        const Vec3d q = Cross(s, edgeB);
        const double b = Dot(s, p) / determinant;
        const double c = Dot(direction, q) / determinant;
        const double distance = Dot(edgeC, q) / determinant;
        if (b < 0.0 || c < 0.0 || b + c > 1.0 || distance < 0.0 || distance > ray.maxDistance) {
            return false;
        }

        candidate.distance = static_cast<float>(distance);
        candidate.weightB = static_cast<float>(b);
        candidate.weightC = static_cast<float>(c);
        return true;
    }

    const BakeTraceScene* trace_;
    bool isReversed_;
};

} // namespace rocks::ignis::test
