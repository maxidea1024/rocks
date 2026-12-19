#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <UiWidget/Lists/IUserListEntry.h>

namespace rocks::ui {

// 항목 객체를 받는 목록 엔트리 계약이다(UE IUserObjectListEntry — Docs/Design/UiToolkit/
// 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.1절). IUserListEntry의 선택·펼침·반납 통지에 더해,
// 엔트리가 새 항목을 보이기 시작할 때 그 항목을 받는다.
//
// C++ 클래스와 Sparks 클래스가 구현한다(ScriptType — 53.7.5절 6항 a). 항목 인자 ObjectHandle은
// Sparks에서 루트 타입 `Object?`로 보인다(Sparks 49장). 목록은 리플렉션 함수 호출 한 경로로
// 부르므로 C++ override와 Sparks 구현이 같은 길을 탄다. Widget은 아직 Sparks가 상속할 수
// 없어(ScriptExtensible 아님) 엔트리 Widget 자체는 C++ controller다.
//
// 사용 예(이름 글자와 선택 테두리를 바꾸는 엔트리):
//   class InventoryEntryWidget : public UserWidget, public IUserObjectListEntry {
//       void OnListItemObjectSet(ObjectHandle item) noexcept override { item_ = item; ... }
//       void OnItemSelectionChanged(bool selected) noexcept override { ... }
//   };
// Sparks(구현과 호출 — 엔진 interface는 기반 IUserListEntry의 함수까지 모두 구현한다, S0324):
//   class RowProbe : Actor, IUserObjectListEntry {
//       fn OnListItemObjectSet(item: Object?) { ... }
//       fn OnItemSelectionChanged(selected: bool) { ... }
//       fn OnItemExpansionChanged(expanded: bool) { }
//       fn OnEntryReleased() { }
//       fn IsListItemSelectable(): bool { return true; }
//   }
//   fn Feed(entry: IUserObjectListEntry, item: Object?) { entry.OnListItemObjectSet(item); }
//
// 스레드: 목록이 붙은 Application의 UI 스레드에서 부른다.
ROCKS_INTERFACE(ScriptType)
class ROCKS_UIWIDGET_API IUserObjectListEntry : public IUserListEntry {
    ROCKS_GENERATED_BODY()

public:
    // 이 엔트리가 item을 보이기 시작한다(새 항목을 받을 때마다 — UE NativeOnListItemObjectSet).
    // 같은 항목의 행이 남은 갱신(번호만 바뀜)에는 부르지 않는다. 선택·생성 사건보다 먼저다.
    ROCKS_FUNCTION(ScriptCallable) virtual void OnListItemObjectSet(ObjectHandle item) noexcept {
        (void)item;
    }

protected:
    ~IUserObjectListEntry() = default;
};

} // namespace rocks::ui
