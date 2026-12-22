#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefArray.h>
#include <UiInventorySample/InventoryItemViewModel.h>

namespace rocks {
class ObjectRegistry;
}

namespace rocks::inventory_sample {

// inventory 견본의 화면 ViewModel이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 6항 b). 화면 에셋의 `Inventory` 슬롯에 들어가고 두 목록 Widget의 `items`가 이 배열에
// 결합된다(53.7.4절 객체 배열 결합 — 배열을 바꾸고 알리면 목록이 차이만 반영한다).
//
// 사용 예(화면을 올리는 쪽 — Manual 슬롯):
//   auto model = objects.NewObject<InventoryViewModel>(access,
//   GeneratedType<InventoryViewModel>::Id()); (void)InventoryViewModel::Populate(objects, access,
//   model.Value().Handle(), 10000); (void)screen.SetViewModel(objects, InventoryViewModelName,
//   model.Value().Handle());
//
// 스레드: 게임 lane(Registry 쓰기 규칙)이다.
ROCKS_CLASS()
class ROCKS_UIINVENTORYSAMPLE_API InventoryViewModel : public Object {
    ROCKS_GENERATED_BODY()

public:
    // Populate가 쓰는 아이콘 색 종류 수다(번호를 이 수로 돌린다).
    static constexpr uint32 IconColorCount = 5;
    // Populate가 쓰는 수량 규칙의 나눔 수다(수량 = 번호 % 이 수 + 1 — 1부터 9).
    static constexpr int32 QuantityCycle = 9;

    explicit InventoryViewModel(Allocator& allocator) noexcept;

    // inventory의 항목을 count개의 새 항목으로 통째로 바꾸고 `items`를 알린다. 항목 n(0부터)은 이름
    // `Item {n}`, 수량 n % 9 + 1, 색 IconColor(n)이다. 새 항목의 outer는 없다(배열이 GC 경로다).
    // 항목 만들기나 배열 바꾸기가 실패하면 배열은 그대로다(만든 항목은 GC가 거둔다). 알리기만
    // 실패하면 배열은 이미 바뀌었다. 오류: inventory가 이 타입이 아니거나
    // 죽었으면 해석 오류(StaleHandle·TypeMismatch), 할당 실패 OutOfMemory, 그 밖은 Registry 오류
    // 그대로다.
    static Result<void> Populate(ObjectRegistry& objects, const ObjectAccessContext& access,
                                 ObjectHandle inventory, uint32 count) noexcept;
    // 항목 번호 n의 아이콘 색이다(다섯 종류를 돌린다).
    static LinearColor IconColor(uint32 index) noexcept;

    // 항목 배열이다(다음 변경까지 유효).
    Span<const ObjectHandle> Items() const noexcept;

private:
    ROCKS_PROPERTY(Name = "items", Notify)
    ObjectRefArray<InventoryItemViewModel> items_;
};

} // namespace rocks::inventory_sample
