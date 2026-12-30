#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshCards.h>
#include <RenderData/RenderMeshShapeKey.h>

namespace rocks::render {

// 메시 하나나, 모양 열쇠가 같은 메시들의 카드 사본이다.
struct RadiaMeshCardSet {
    explicit RadiaMeshCardSet(Allocator& allocator) noexcept : cards(allocator) {
    }

    Vec3 boundsMin;
    Vec3 boundsMax;
    bool mostlyTwoSided = false;
    Array<RenderMeshCard> cards;
    // 표가 준 번호다(1부터, 다시 쓰지 않는다). 두 메시의 카드가 같은 것인지 견준다.
    uint64 serial = 0;
    // 이 카드를 쓰는 메시 수와 그 열쇠다(나눠 쓰지 않으면 비어 있다).
    uint32 meshes = 1;
    RenderMeshShapeKey shapeKey;
};

// 메시마다의 카드다(Docs/Design/Renderer 37.5f절 3.5). 메시 번호로 찾는다. 모양 열쇠가 같은 메시는
// 한 벌을 나눠 쓴다(53.14.6절). 그래서 LOD를 바꾼 인스턴스가 카드를 다시 놓지 않는다.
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
        : allocator_(&allocator), sets_(allocator), freeSets_(allocator), setOfMesh_(allocator),
          setOfShape_(allocator) {
    }

    // desc는 ValidateRenderMeshCards를 통과한 값이다. 같은 shapeKey의 카드가 다르면 Error를 남기고
    // 이 메시만 따로 둔다. 오류: 그 메시가 이미 있음 AlreadyExists, 할당 실패(표는 그대로다).
    Result<void> Track(uint32 meshIndex, const RenderMeshCardsDesc& desc,
                       const RenderMeshShapeKey& shapeKey = {}) noexcept;

    // 없는 메시면 아무것도 하지 않는다. 나눠 쓰는 마지막 메시가 빠지면 카드를 지운다.
    void Untrack(uint32 meshIndex) noexcept;

    // 카드가 없는 메시는 null이다. 다음 Track·Untrack 전까지 유효하다.
    const RadiaMeshCardSet* Find(uint32 meshIndex) const noexcept {
        const uint32 set = SetOf(meshIndex);
        return set != NoSet ? sets_[set].Get() : nullptr;
    }

private:
    static constexpr uint32 NoSet = NumericLimits<uint32>::Max();

    uint32 SetOf(uint32 meshIndex) const noexcept {
        return meshIndex < setOfMesh_.Size() ? setOfMesh_[meshIndex] : NoSet;
    }

    Allocator* allocator_;
    // 카드 한 벌씩과 빈 자리, 메시 번호 → 자리, 모양 열쇠 → 나눠 쓸 자리다.
    Array<UniquePtr<RadiaMeshCardSet>> sets_;
    Array<uint32> freeSets_;
    Array<uint32> setOfMesh_;
    HashMap<RenderMeshShapeKey, uint32> setOfShape_;
    uint64 nextSerial_ = 1;
};

} // namespace rocks::render
