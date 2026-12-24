#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>

namespace rocks::ignis {

// 볼륨 라이트맵의 벽돌 하나다.
struct BakeVolumeBrick {
    friend constexpr bool operator==(const BakeVolumeBrick&,
                                     const BakeVolumeBrick&) noexcept = default;

    // 낮은 쪽 꼭짓점의 색인 칸이다.
    IntVec3 cell;
    uint32 step = 0;
    // 이 벽돌을 가진 Level이다(BakeInstance::level). 단계 1과 2는 늘 주 Level(0)이다.
    uint32 level = 0;

    // 벽돌 안 표본점(x + y·4 + z·16)의 h₀ 단위 번호다.
    IntVec3 SampleAt(uint32 point) const noexcept {
        const int32 index = static_cast<int32>(point);
        const IntVec3 local(index % BakeVolumeBrickSize,
                            index / BakeVolumeBrickSize % BakeVolumeBrickSize,
                            index / (BakeVolumeBrickSize * BakeVolumeBrickSize));
        return cell * BakeVolumeBrickSize + local * BakeVolumeBrickCells(step);
    }
};

// 볼륨 라이트맵의 벽돌 나무다(Docs/Design/Ignis 14.18.4절). 가장 거친 벽돌이 볼륨을 채우고, 기하와
// 밀도 볼륨과 Static 광원 곁에 더 고운 벽돌이 있다. 벽돌은 (단계 내림차순, z, y, x) 순서다.
//
// 그림자를 드리우는 인스턴스가 없으면 벽돌이 없다. 볼륨을 굽지 않는다.
//
// 예:
//   auto tree = BuildBakeVolumeTree(scene, splitter, allocator);
//   ... backend.Prepare(scene, cancel) ...
//   auto trimmed = TrimBakeVolumeTree(tree.Value(), scene, backend, splitter, cancel);
struct BakeVolumeTree {
    explicit BakeVolumeTree(Allocator& allocator) noexcept : bricks(allocator) {
    }

    BakeVolumeGrid grid;
    Array<BakeVolumeBrick> bricks;
    // 셀을 키웠으면 그 까닭이다. 설정한 간격은 BakeSceneSettings에 있다.
    BakeVolumeGrowth growth = BakeVolumeGrowth::None;
    // TrimBakeVolumeTree가 뺀 수다. 묻힌 벽돌과 메모리 상한으로 거둔 벽돌이다.
    uint32 buriedBricks = 0;
    uint32 droppedBricks = 0;
};

// 그림자를 드리우는 Stationary 하늘이 있어 하늘 가림 층을 두는지다(라이트맵과 같은 조건).
ROCKS_IGNISCORE_API bool HasBakeVolumeSky(const BakeScene& scene) noexcept;

// 벽돌 하나가 런타임에 차지하는 byte다(테두리를 더한 5³ texel, 모든 층).
ROCKS_IGNISCORE_API uint32 BakeVolumeBrickBytes(const BakeScene& scene) noexcept;

// 메모리 상한 안에 드는 벽돌 수다.
ROCKS_IGNISCORE_API uint32 BakeVolumeBrickLimit(const BakeScene& scene) noexcept;

// 장면에서 나무를 만든다. 스레드 수와 조각의 순서가 결과를 바꾸지 않는다.
//
// 인자: scene은 ValidateBakeScene을 통과한 장면이다. allocator는 여러 스레드가 함께 쓴다.
// 실패: OutOfMemory, Cancelled, InvalidArgument(장면의 범위가 유한하지 않거나 터무니없이 멂).
ROCKS_IGNISCORE_API Result<BakeVolumeTree> BuildBakeVolumeTree(const BakeScene& scene,
                                                               BakeWorkSplitter& splitter,
                                                               Allocator& allocator) noexcept;

// 표본점이 모두 다른 물체 속에 묻힌 벽돌을 빼고, 남은 수가 메모리 상한을 넘으면 단계 0 벽돌을
// 기하에서 먼 것부터 거둔다. 밀도 볼륨이 요청한 벽돌은 마지막에 거둔다. 단계 1과 2는 상한 때문에
// 거두지 않는다.
//
// 인자: tree는 같은 장면의 BuildBakeVolumeTree 결과, backend는 그 장면으로 준비한 것이다.
// 실패: OutOfMemory, Cancelled, 백엔드의 오류. 실패하면 tree를 쓰지 않는다.
ROCKS_IGNISCORE_API Result<void> TrimBakeVolumeTree(BakeVolumeTree& tree, const BakeScene& scene,
                                                    BakeBackend& backend,
                                                    BakeWorkSplitter& splitter,
                                                    const CancelToken& cancel) noexcept;

} // namespace rocks::ignis
