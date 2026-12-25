#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshCards.h>

namespace rocks::render {

// 메시 하나의 카드 사본이다.
struct RadiaMeshCardSet {
    explicit RadiaMeshCardSet(Allocator& allocator) noexcept : cards(allocator) {
    }

    Vec3 boundsMin;
    Vec3 boundsMax;
    bool mostlyTwoSided = false;
    Array<RenderMeshCard> cards;
};

// 메시마다의 카드다(Docs/Design/Renderer 37.5f절 3.5). 메시 번호로 찾는다.
//
// 사용 예:
//   (void)table.Track(meshIndex, *desc.cards);    // 메시 추가
//   const RadiaMeshCardSet* set = table.Find(meshIndex);
//   table.Untrack(meshIndex);                     // 메시 제거
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaMeshCardTable {
public:
    explicit RadiaMeshCardTable(Allocator& allocator) noexcept
        : allocator_(&allocator), sets_(allocator) {
    }

    // desc는 ValidateRenderMeshCards를 통과한 값이다. 오류: 할당 실패(그대로).
    Result<void> Track(uint32 meshIndex, const RenderMeshCardsDesc& desc) noexcept;

    // 없는 메시면 아무것도 하지 않는다.
    void Untrack(uint32 meshIndex) noexcept;

    // 카드가 없는 메시는 null이다. 다음 Track·Untrack 전까지 유효하다.
    const RadiaMeshCardSet* Find(uint32 meshIndex) const noexcept {
        return meshIndex < sets_.Size() ? sets_[meshIndex].Get() : nullptr;
    }

private:
    Allocator* allocator_;
    Array<UniquePtr<RadiaMeshCardSet>> sets_;
};

} // namespace rocks::render
