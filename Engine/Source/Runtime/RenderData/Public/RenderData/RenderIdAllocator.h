#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

// 렌더 id 할당기다(Docs/Design/Renderer 22.2절). 게임 lane 전용이고 동기화하지 않는다. Core
// SlotArray와 같이 generation은 1부터 오르고 최대값에 닿은 index는 폐기한다. 다른 점: 해제한
// index를 바로 다시 주지 않는다. Release는 보류 목록에 넣고, 그 해제를 실은 프레임 packet을 제출한
// 뒤 CommitReleases를 불러야 할당 가능 목록으로 옮긴다. 그래서 한 packet 안에 "제거한 index의 새
// 추가"가 생기지 않는다.
//
// 사용 예(게임 lane 프레임):
//   auto id = allocator.Allocate();          // 새 인스턴스
//   allocator.Release(old);                  // 제거 명령과 함께
//   lane.SubmitFrame(...);                   // 제거를 실은 packet 제출
//   allocator.CommitReleases();              // 이제 그 index를 다시 줄 수 있다
namespace rocks::render {

class ROCKS_RENDERDATA_API RenderIdAllocator {
public:
    // maxGeneration은 index 하나가 받을 최대 generation이다(닿으면 그 index를 폐기 — SlotArray와
    // 같다, 0이면 Fatal). 시험은 작은 값으로 폐기를 본다.
    explicit RenderIdAllocator(Allocator& allocator,
                               uint32 maxGeneration = DefaultMaxGeneration) noexcept;

    // uint32 최대값은 편집 picking 결과의 요소 표지 generation이라(49.4절
    // EditorPickElementGenerationValue) id generation이 되지 않게 하나 아래다.
    static constexpr uint32 DefaultMaxGeneration = NumericLimits<uint32>::Max() - 1;

    RenderIdAllocator(const RenderIdAllocator&) = delete;
    RenderIdAllocator& operator=(const RenderIdAllocator&) = delete;

    // 새 id다. 할당 가능 목록의 작은 index부터 쓰고 없으면 새 index다. 오류:
    // CapacityExceeded(index가 RenderIdIndexLimit에 닿음), 할당 실패.
    Result<SlotHandle> Allocate() noexcept;

    // id를 해제한다(보류 — CommitReleases 전에는 다시 주지 않는다). 살아 있는 id가 아니면
    // InvalidArgument(이중 해제·stale handle). 오류: 할당 실패.
    Result<void> Release(SlotHandle handle) noexcept;

    // 보류 해제를 할당 가능 목록으로 옮긴다(해제를 실은 packet 제출 뒤 — 보류를 정렬해 한 번에
    // merge한다, O((할당 가능 + 보류) + 보류 log 보류)). 오류: 할당 실패(아무것도 바뀌지 않는다).
    Result<void> CommitReleases() noexcept;

    // 살아 있는 id인가.
    bool IsAlive(SlotHandle handle) const noexcept;

    // 지금까지 만든 index 수(가장 큰 index + 1)다.
    uint32 IndexCount() const noexcept {
        return static_cast<uint32>(generations_.Size());
    }

private:
    uint32 maxGeneration_;
    // index마다 현재 generation(살아 있으면 그 값, 해제됐으면 다음에 줄 값 − 1)과 살아 있음이다.
    Array<uint32> generations_;
    Array<bool> alive_;
    // 할당 가능 index(내림차순 — 끝이 가장 작다)와 보류 해제 index다.
    Array<uint32> available_;
    Array<uint32> pending_;
};

} // namespace rocks::render
