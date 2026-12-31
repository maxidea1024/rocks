#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderInstanceLods.h>
#include <Renderer/InstanceLodRule.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

class RenderScene;

// 묶음의 LOD가 바뀐 뒤 이만큼의 프레임 동안 그대로면 정적 그림자 캐시에 담는다(Docs/Design/Renderer
// 55.6절). 그동안은 움직이는 물체처럼 매 프레임 그린다. 카메라가 걷는 동안 캐시 전체를 매 프레임
// 다시 그리지 않게 한다. 그림은 어느 쪽이든 같다.
inline constexpr uint64 InstanceLodSettleFrames = 16;

// 판정한 묶음 하나다.
struct InstanceGroupLods {
    uint32 row = 0;
    // InstanceLodSelection 안에서 이 묶음의 첫 chunk 자리다.
    uint32 firstChunk = 0;
    // 인스턴스가 쓰는 LOD의 bit다(bit 번호는 목록의 순번). 인스턴스가 없으면 0이다.
    uint32 lodMask = 0;
    // 모든 chunk의 답의 해시다.
    uint64 hash = 0;
    // 해시가 마지막으로 바뀐 프레임이다.
    uint64 changedFrame = 0;
};

// 카메라 집합 하나가 인스턴스 묶음마다 고른 LOD다(Docs/Design/Renderer 55.6절). view마다 하나이고,
// 여러 view가 같이 쓰는 그림자가 하나를 더 갖는다. 그 카메라로 그리는 모든 pass가 같은 답을 쓴다.
// LOD를 고르지 않는 묶음(RenderScene::SelectsInstanceLods가 거짓)은 없다. 그런 묶음은 첫 LOD로
// 그린다.
//
// 사용 예(렌더 lane):
//   (void)selection.Select(scene, cameras, viewKey, frame, scheduler, scratch);
//   const DrawRows rows(visibleRows.View(), &visibleInstances, &selection);
//
// 스레드: 렌더 lane 전용이다. Select만 worker를 쓴다.
class ROCKS_RENDERER_API InstanceLodSelection {
public:
    explicit InstanceLodSelection(Allocator& allocator) noexcept;

    // scene의 묶음을 모두 판정한다. 카메라가 여럿이면 가장 자세한 답이고, 없으면 판정한 묶음이
    // 없다. cameraKey는 이 카메라 집합을 프레임 사이에 알아보는 값이다. 앞 프레임과 다르면 모든
    // 묶음이 방금 바뀐 것이다. frame은 렌더러의 프레임 번호다. scratch는 여러 스레드가 해제한다.
    // 오류: 할당 실패(판정한 묶음이 없다).
    Result<void> Select(const RenderScene& scene, Span<const InstanceLodCamera> cameras,
                        uint64 cameraKey, uint64 frame, WorkerScheduler& scheduler,
                        Allocator& scratch) noexcept;

    // 판정한 묶음을 모두 잊는다. 용량은 남긴다.
    void Clear() noexcept;

    // 판정하지 않은 행이면 nullptr이다.
    const InstanceGroupLods* Find(uint32 row) const noexcept;

    // chunk에서 순번 order의 LOD로 그리는 자리의 bit다. 빈 자리의 bit에는 뜻이 없다.
    uint64 SlotsOf(const InstanceGroupLods& group, uint32 chunk, uint32 order) const noexcept {
        const uint32 value = chunks_[group.firstChunk + chunk];
        if (value < FirstMixed) {
            return value == order ? NumericLimits<uint64>::Max() : 0;
        }

        return mixed_[value - FirstMixed].slots[order];
    }

    // 인스턴스가 있는 자리 slot을 그리는 LOD의 순번이다.
    uint32 OrderOf(const InstanceGroupLods& group, uint32 slot) const noexcept;

    // 판정한 묶음이다(행 오름차순).
    Span<const InstanceGroupLods> Groups() const noexcept {
        return groups_.View();
    }

    // LOD가 한동안 바뀌지 않아 정적 그림자 캐시에 담아도 되는가다.
    bool IsSettled(const InstanceGroupLods& group) const noexcept {
        return frame_ - group.changedFrame >= InstanceLodSettleFrames;
    }

    // 자리마다 LOD가 다른 chunk 수다(시험과 측정).
    usize MixedChunkCount() const noexcept {
        return mixed_.Size();
    }

private:
    // chunks_의 값이 이보다 작으면 chunk 전체의 순번, 아니면 mixed_의 번호 + 이 값이다.
    static constexpr uint32 FirstMixed = static_cast<uint32>(RenderMaxInstanceLods);

    // 자리마다 LOD가 다른 chunk다.
    struct MixedChunk {
        uint64 slots[RenderMaxInstanceLods] = {};
    };

    // 앞 프레임과 견줘 changedFrame을 정한다. 둘 다 행 오름차순이다.
    void CompareWithPrevious(bool sameCameras) noexcept;

    Array<InstanceGroupLods> groups_;
    Array<InstanceGroupLods> previous_;
    // 판정한 묶음의 chunk를 이은 것이다.
    Array<uint32> chunks_;
    Array<MixedChunk> mixed_;
    uint64 cameraKey_ = 0;
    uint64 frame_ = 0;
};

} // namespace rocks::render
