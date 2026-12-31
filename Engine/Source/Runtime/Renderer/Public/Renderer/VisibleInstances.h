#pragma once

#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderInstanceGroup.h>

// 인스턴스 묶음 가운데 그릴 부분이다(Docs/Design/Renderer 55.5절). 자리 하나하나가 아니라 자리
// 64개짜리 chunk를 고른다. chunk 안에서 어느 자리를 그리는가는 묶음의 bit(점유, 부호, 움직임)가
// 정한다.
//
// 사용 예(묶음 행의 인스턴스를 도는 쪽):
//   render::ForEachDrawnChunk(*scene.InstanceGroup(row), rows.instances, row,
//                             [&](uint32 chunk, uint32 firstInstance, uint64 slots) noexcept {
//                                 uint64 left = group->OccupiedMask(chunk) & slots;
//                                 ...
//                             });
namespace rocks::render {

class InstanceLodSelection;
class RenderScene;

// chunk의 모든 자리다.
inline constexpr uint64 AllChunkSlots = NumericLimits<uint64>::Max();

// 그리는 chunk 하나다.
struct VisibleInstanceChunk {
    // 묶음 안 chunk 번호다. 자리는 chunk × 64부터다.
    uint32 chunk = 0;
    // 이 묶음에서 앞선 chunk들의 인스턴스 수다. 후보 번호(27.4절)를 정한다.
    uint32 firstInstance = 0;
    // 그리는 자리의 bit다. 카드 capture처럼 인스턴스 하나만 그리는 쪽이 줄인다. 후보 번호는 이
    // bit와 무관하게 점유한 자리로 센다.
    uint64 slots = AllChunkSlots;
};

// 묶음 하나의 그리는 chunk 구간이다.
struct VisibleInstanceGroup {
    uint32 row = 0;
    uint32 firstChunk = 0;
    uint32 chunkCount = 0;
    // 그 chunk들의 인스턴스 수다. 0이면 그릴 것이 없다.
    uint32 instanceCount = 0;
};

// 카메라나 그림자 하나가 그리는 chunk 목록이다. 만드는 것은 InstanceVisibility.h의 함수다.
struct ROCKS_RENDERER_API VisibleInstances {
    explicit VisibleInstances(Allocator& allocator) noexcept
        : groups(allocator), chunks(allocator) {
    }

    // 용량은 남긴다.
    void Clear() noexcept {
        groups.Clear();
        chunks.Clear();
    }

    // row 묶음의 자리 slot 하나만 그리는 목록으로 바꾼다. 오류: 할당 실패(목록이 빈다).
    Result<void> SetOnly(uint32 row, uint32 slot) noexcept;

    // row의 항목이다. 이 목록이 판정하지 않은 행이면 nullptr이고, 그런 묶음은 모두 그린다.
    const VisibleInstanceGroup* Find(uint32 row) const noexcept;

    // 장면 행 오름차순이다.
    Array<VisibleInstanceGroup> groups;
    Array<VisibleInstanceChunk> chunks;
};

// 그릴 장면 행과, 그 가운데 묶음 행에서 그릴 부분이다. instances가 null이면 묶음은 모든 인스턴스를
// 그린다. lods가 null이면 모든 인스턴스를 첫 LOD로 그린다(55.6절). 행 목록(Span·C 배열, Array는
// View())에서 바로 만들 수 있다. 가리키는 목록은 이 값보다 오래 살아야 한다.
struct DrawRows {
    DrawRows() noexcept = default;

    template <typename Rows>
        requires IsConvertibleV<const Rows&, Span<const uint32>>
    DrawRows(const Rows& list) noexcept : rows(list) {
    }

    DrawRows(Span<const uint32> list, const VisibleInstances* visible,
             const InstanceLodSelection* selection = nullptr) noexcept
        : rows(list), instances(visible), lods(selection) {
    }

    Span<const uint32> rows;
    const VisibleInstances* instances = nullptr;
    const InstanceLodSelection* lods = nullptr;
};

// row 하나가 갖는 후보 번호 수다: 묶음이면 instances가 그리는 인스턴스 수(점유한 자리 모두 —
// 부호나 움직임으로 거르기 전), 다른 행은 1이다. 묶음을 만드는 쪽과 GPU에 후보 목록을 올리는 쪽이
// 같은 번호를 쓰게 둘 다 이것으로 센다(27.4절).
ROCKS_RENDERER_API uint32 CandidatesOfRow(const RenderScene& scene,
                                          const VisibleInstances* instances, uint32 row) noexcept;

// rows의 후보 수다(CandidatesOfRow의 합).
ROCKS_RENDERER_API uint32 CountCandidates(const RenderScene& scene, const DrawRows& rows) noexcept;

// row의 묶음 group에서 그릴 chunk마다 body(chunk 번호, 앞선 인스턴스 수, 그리는 자리의 bit)를
// chunk 번호 순으로 부른다. visible이 null이거나 row를 판정하지 않았으면 인스턴스가 있는 모든
// chunk다.
template <typename Body>
void ForEachDrawnChunk(const RenderInstanceGroup& group, const VisibleInstances* visible,
                       uint32 row, Body&& body) noexcept {
    const VisibleInstanceGroup* entry = visible != nullptr ? visible->Find(row) : nullptr;
    if (entry != nullptr) {
        for (const VisibleInstanceChunk& chunk :
             visible->chunks.View().Slice(entry->firstChunk, entry->chunkCount)) {
            body(chunk.chunk, chunk.firstInstance, chunk.slots);
        }

        return;
    }

    uint32 firstInstance = 0;
    for (uint32 chunk = 0; chunk < group.ChunkCount(); ++chunk) {
        const uint64 occupied = group.OccupiedMask(chunk);
        if (occupied != 0) {
            body(chunk, firstInstance, AllChunkSlots);
            firstInstance += static_cast<uint32>(platform::PlatformMath::PopCount64(occupied));
        }
    }
}

} // namespace rocks::render
