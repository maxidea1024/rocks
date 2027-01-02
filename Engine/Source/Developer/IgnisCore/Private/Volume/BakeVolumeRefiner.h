#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>

#include "../Scene/BakeBox.h"
#include "../Scene/BakeLightBounds.h"
#include "BakeMeshClusters.h"

namespace rocks::ignis {

// 단계 0 벽돌 하나가 담긴 기하에서 먼 정도(cm)다.
struct BakeVolumeDistance {
    IntVec3 cell;
    double distance = 0.0;
};

// 볼륨의 칸을 세분하는 판정이다(Docs/Design/Ignis 14.18.4절 — UE ShouldRefineVoxel). 삼각형
// 묶음(BakeMeshClusters)을 가장 거친 벽돌에 나눠 담아 두고, 세분한 칸에 닿은 묶음만 다음 단계로
// 넘긴다. 삼각형은 칸을 판정할 때 편다. 그래서 목록은 삼각형 수가 아니라 묶음 수로 는다.
//
// 순서: Prepare → Bin → RefineTops(격자를 바꿀 때마다 둘 다) → Refine·Measure. 모두 결정적
// 부동소수점 상태에서 부른다.
// 스레드: Bin과 RefineTops는 안에서 일을 나눈다. Refine과 Measure는 여러 스레드가 함께 부른다.
class BakeVolumeRefiner {
public:
    BakeVolumeRefiner(const BakeScene& scene, Allocator& allocator) noexcept;

    // 중요도 상자, Static 광원, 메시마다의 묶음을 준비한다. 실패: OutOfMemory, Cancelled.
    ErrorCode Prepare(BakeWorkSplitter& splitter) noexcept;

    // 볼륨이 덮을 범위다(장면 원점 기준).
    const BakeBox& Range() const noexcept {
        return range_;
    }

    // 묶음을 grid의 가장 거친 벽돌에 나눠 담는다. 실패: OutOfMemory, Cancelled.
    ErrorCode Bin(const BakeVolumeGrid& grid, BakeWorkSplitter& splitter) noexcept;

    // 가장 거친 벽돌마다 단계 1 벽돌을 찾는다. 실패: OutOfMemory, Cancelled.
    ErrorCode RefineTops(BakeWorkSplitter& splitter) noexcept;

    usize TopCount() const noexcept;

    // 가장 거친 벽돌 top의 색인 칸이다. 번호는 x, y, z 순이다.
    IntVec3 TopCell(usize top) const noexcept;

    // RefineTops가 찾은 단계 1 벽돌이다.
    usize MiddleCount() const noexcept {
        return middles_.Size();
    }

    const BakeVolumeBrick& MiddleAt(usize middle) const noexcept {
        return parts_[middles_[middle].top].bricks[middles_[middle].index];
    }

    // 단계 1 벽돌 middle 안에 만들 단계 0 벽돌을 out에 더한다.
    ErrorCode Refine(usize middle, Array<BakeVolumeBrick>& out) const noexcept;

    // middle 안 단계 0 벽돌마다의 거리를 out에 더한다.
    ErrorCode Measure(usize middle, Array<BakeVolumeDistance>& out) const noexcept;

private:
    // 인스턴스의 삼각형 묶음 하나다. cluster는 그 메시의 묶음 번호다.
    struct Ref {
        uint32 instance = 0;
        uint32 cluster = 0;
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

    // 밀도 볼륨과 그 경계 상자다.
    struct Density {
        const BakeDensityVolume* volume = nullptr;
        BakeBox box;
    };

    // 한 스레드가 나눠 담는 이어진 묶음들이다. 인스턴스와 section의 경계를 넘는다.
    struct Chunk {
        uint32 instance = 0;
        uint32 section = 0;
        uint32 cluster = 0;
        uint32 count = 0;
    };

    // 가장 거친 벽돌 하나의 단계 1 벽돌과, 벽돌마다 닿은 묶음이다.
    struct Part {
        explicit Part(Allocator& allocator) noexcept
            : bricks(allocator), refs(allocator), firstRef(allocator) {
        }

        Array<BakeVolumeBrick> bricks;
        Array<Ref> refs;
        // 벽돌마다 refs의 시작이다.
        Array<usize> firstRef;
    };

    // 단계 1 벽돌의 자리다.
    struct Middle {
        uint32 top = 0;
        uint32 index = 0;
    };

    enum class Decision : uint8 {
        Keep,
        // 밀도 볼륨이나 광원이 세분했다. 주인은 주 Level이다.
        Forced,
        Light,
        Geometry,
    };

    // 그림자를 드리우는 LOD 0 인스턴스가 쓰는 메시를 묶는다.
    ErrorCode BuildClusters(BakeWorkSplitter& splitter) noexcept;
    // 불투명한 그림자를 드리우는 section의 묶음 수다. 아니면 0이다.
    uint32 OccludingClusters(uint32 instance, uint32 section) const noexcept;
    ErrorCode ListChunks() noexcept;
    // chunk의 묶음마다 visit(묶음)을 부른다.
    template <class Visit>
    void ForEachCluster(const Chunk& chunk, const Visit& visit) const noexcept;
    // ref의 넓이 있는 삼각형마다 visit(삼각형)을 부른다.
    template <class Visit>
    void ForEachTriangle(const Ref& ref, const Visit& visit) const noexcept;
    // 묶음의 삼각형을 모두 감싼 장면 상자다.
    BakeBox ClusterBox(const Ref& ref) const noexcept;

    Triangle ReadTriangle(const BakeInstance& instance, uint32 firstIndex) const noexcept;
    // 단계 step 벽돌의 칸마다 세분할지 정한다. 삼각형마다 touch(refs의 번호, 삼각형, 닿은 칸)을
    // 부르고, 그다음 세분할 칸마다 visit(자식, 판정, 칸 번호)를 부른다.
    template <class Touch, class Visit>
    ErrorCode ForEachChild(const IntVec3& cell, uint32 step, Span<const Ref> refs,
                           const Touch& touch, const Visit& visit) const noexcept;
    ErrorCode RefineTop(usize top) noexcept;
    uint64 CellsReached(const Triangle& triangle, const Vec3d& low, double edge) const noexcept;
    Decision Decide(const BakeBox& box, uint32 childStep, bool hasGeometry) const noexcept;
    bool IsLit(const BakeBox& box) const noexcept;
    Span<const Ref> RefsOf(usize top) const noexcept;
    Span<const Ref> MiddleRefs(usize middle) const noexcept;

    const BakeScene* scene_;
    Allocator* allocator_;
    BakeVolumeGrid grid_;
    BakeBox range_;
    // 세분할 수 있는 범위다. 칸이 하나와라도 겹쳐야 한다.
    Array<BakeBox> importance_;
    Array<Light> lights_;
    Array<Density> densities_;
    // 메시마다의 묶음이다. 쓰지 않는 메시는 비어 있다.
    Array<BakeMeshClusters> clusters_;
    Array<Chunk> chunks_;
    Array<Ref> refs_;
    // 가장 거친 벽돌마다 refs_의 시작이다. 원소가 하나 더 있다.
    Array<uint64> firstRef_;
    // 가장 거친 벽돌마다의 결과다.
    Array<Part> parts_;
    Array<Middle> middles_;
};

} // namespace rocks::ignis
