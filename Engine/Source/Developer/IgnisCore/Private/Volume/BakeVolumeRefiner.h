#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>

#include "../Scene/BakeBox.h"
#include "../Scene/BakeLightBounds.h"

namespace rocks::ignis {

// 단계 0 벽돌 하나가 담긴 기하에서 먼 정도(cm)다.
struct BakeVolumeDistance {
    IntVec3 cell;
    double distance = 0.0;
};

// 가장 거친 벽돌 하나를 세분하는 판정이다(Docs/Design/Ignis 14.18.4절 — UE ShouldRefineVoxel).
// 삼각형을 가장 거친 벽돌에 나눠 담아 두고, 세분한 칸에 닿은 삼각형만 다음 단계로 넘긴다.
//
// 순서: Prepare → Bin(격자를 바꿀 때마다) → Refine·Measure. 모두 결정적 부동소수점 상태에서 부른다.
// 스레드: Refine과 Measure는 여러 스레드가 함께 부른다.
class BakeVolumeRefiner {
public:
    BakeVolumeRefiner(const BakeScene& scene, Allocator& allocator) noexcept;

    // 중요도 상자와 Static 광원을 준비한다. 실패: OutOfMemory.
    ErrorCode Prepare() noexcept;

    // 볼륨이 덮을 범위다(장면 원점 기준).
    const BakeBox& Range() const noexcept {
        return range_;
    }

    // 삼각형을 grid의 가장 거친 벽돌에 나눠 담는다. 실패: OutOfMemory.
    ErrorCode Bin(const BakeVolumeGrid& grid) noexcept;

    usize TopCount() const noexcept;

    // 가장 거친 벽돌 top의 색인 칸이다. 번호는 x, y, z 순이다.
    IntVec3 TopCell(usize top) const noexcept;

    // top 안에 만들 단계 finestStep 이상의 벽돌을 out에 더한다. top 자신은 넣지 않는다.
    ErrorCode Refine(usize top, uint32 finestStep, Array<BakeVolumeBrick>& out) const noexcept;

    // top 안 단계 0 벽돌마다의 거리를 out에 더한다.
    ErrorCode Measure(usize top, Array<BakeVolumeDistance>& out) const noexcept;

private:
    // 인스턴스의 삼각형 하나다. firstIndex는 BakeMesh::indices 안의 자리다.
    struct Ref {
        uint32 instance = 0;
        uint32 firstIndex = 0;
    };

    struct Triangle {
        Vec3d a;
        Vec3d b;
        Vec3d c;
        double area = 0.0;
        // 칸을 넓히는 비율이다.
        double expansion = 0.0;
        // world 넓이에 대한 라이트맵 texel 수의 두 배다. 라이트맵이 없으면 무한대다.
        double texelDensity = 0.0;
        uint32 level = 0;
    };

    struct Light {
        const BakeLight* light = nullptr;
        BakeLightEmitter emitter;
        double radius = 0.0;
    };

    // 세분한 결과를 받는 곳이다. 둘 가운데 하나만 있다.
    struct Output {
        Array<BakeVolumeBrick>* bricks = nullptr;
        Array<BakeVolumeDistance>* distances = nullptr;
        uint32 finestStep = 0;
    };

    enum class Decision : uint8 {
        Keep,
        // 밀도 볼륨이나 광원이 세분했다. 주인은 주 Level이다.
        Forced,
        Light,
        Geometry,
    };

    template <class Visit>
    void ForEachTriangle(const Visit& visit) const noexcept;

    Triangle ReadTriangle(const Ref& ref) const noexcept;
    ErrorCode RefineBrick(const IntVec3& cell, uint32 step, Span<const Ref> refs,
                          const Output& output) const noexcept;
    uint64 CellsReached(const Triangle& triangle, const Vec3d& low, double edge) const noexcept;
    Decision Decide(const BakeBox& box, uint32 childStep, bool hasGeometry) const noexcept;
    bool IsLit(const BakeBox& box) const noexcept;
    double MeanDistance(const IntVec3& cell, Span<const Ref> refs, Span<const uint64> reached,
                        uint32 child) const noexcept;
    ErrorCode Emit(const BakeVolumeBrick& child, Decision decision, Span<const Ref> refs,
                   Span<const uint64> reached, uint32 childIndex,
                   const Output& output) const noexcept;
    Span<const Ref> RefsOf(usize top) const noexcept;

    const BakeScene* scene_;
    Allocator* allocator_;
    BakeVolumeGrid grid_;
    BakeBox range_;
    // 세분할 수 있는 범위다. 칸이 하나와라도 겹쳐야 한다.
    Array<BakeBox> importance_;
    Array<Light> lights_;
    Array<Ref> refs_;
    // 가장 거친 벽돌마다 refs_의 시작이다. 원소가 하나 더 있다.
    Array<uint64> firstRef_;
};

} // namespace rocks::ignis
