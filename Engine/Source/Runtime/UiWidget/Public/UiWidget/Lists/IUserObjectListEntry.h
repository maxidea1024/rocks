#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <UiWidget/Lists/IUserListEntry.h>

namespace rocks::ui {

// 항목 객체를 받는 목록 엔트리 계약이다(UE IUserObjectListEntry — Docs/Design/UiToolkit/
// 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.1절). IUserListEntry의 선택·펼침·반납 통지에 더해,
// 엔트리가 새 항목을 보이기 시작할 때 그 항목을 받는다.
//
// C++ 클래스만 구현한다(NativeOnly): 항목 인자 ObjectHandle은 대상이 rocks::Object라 Sparks가
// 표기하지 못한다(SparksBinding B14 RMC2602 — Sparks에 UE UObject처럼 모든 객체를 받는 타입이
// 없다). Sparks controller는 IUserListEntry를 구현한다. 목록은 리플렉션 함수 호출로 부른다.
//
// 사용 예(이름 글자와 선택 테두리를 바꾸는 엔트리):
//   class InventoryEntryWidget : public UserWidget, public IUserObjectListEntry {
//       void OnListItemObjectSet(ObjectHandle item) noexcept override { item_ = item; ... }
//       void OnItemSelectionChanged(bool selected) noexcept override { ... }
//   };
//
// 스레드: 목록이 붙은 Application의 UI 스레드에서 부른다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_UIWIDGET_API IUserObjectListEntry : public IUserListEntry {
    ROCKS_GENERATED_BODY()

public:
    // 이 엔트리가 item을 보이기 시작한다(새 항목을 받을 때마다 — UE NativeOnListItemObjectSet).
    // 같은 항목의 행이 남은 갱신(번호만 바뀜)에는 부르지 않는다. 선택·생성 사건보다 먼저다.
    ROCKS_FUNCTION() virtual void OnListItemObjectSet(ObjectHandle item) noexcept {
        (void)item;
    }

protected:
    ~IUserObjectListEntry() = default;
};

} // namespace rocks::ui
