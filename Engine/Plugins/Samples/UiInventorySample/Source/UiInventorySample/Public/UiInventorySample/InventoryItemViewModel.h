#pragma once

#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::inventory_sample {

// inventory 견본의 항목 ViewModel이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.5절 6항 b — UE MVVM UMVVMViewModelBase에 해당). 엔트리 위젯의 `Item` 슬롯에 들어가고 엔트리
// 에셋이 세 필드를 이름·수량 글자와 색 칸에 결합한다(Sandbox엔 글꼴 서비스가 없어 색 칸으로 종류를
// 보인다). 세 필드 모두 Notify라 바꾸면 결합이 다시 돈다.
//
// 사용 예(고른 항목 사용 — 화면이 Accept로 부른다):
//   auto item = objects.ResolveForWrite<InventoryItemViewModel>(access, handle);
//   auto used = item.Value().Get().Value()->Use();   // 수량 하나 줄임, 0이면 거짓
//
// 스레드: 게임 lane(Registry 쓰기 규칙)이다.
ROCKS_CLASS()
class ROCKS_UIINVENTORYSAMPLE_API InventoryItemViewModel : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit InventoryItemViewModel(Allocator& allocator) noexcept;

    // 수량을 하나 줄이고 알린다. 이미 0이면 그대로 두고 거짓이다(Info 로그는 부르는 쪽 몫). 오류:
    // 통지 검사 실패(접근 문맥·스레드 — Object::SetAndNotify와 같다).
    Result<bool> Use() noexcept;

    // 이름을 바꾸고 알린다(같으면 false). 오류는 Use와 같다.
    Result<bool> SetName(Text name) noexcept;
    // 수량을 바꾸고 알린다(같으면 false). 음수는 InvalidArgument이고 값은 그대로다.
    Result<bool> SetQuantity(int32 quantity) noexcept;
    // 아이콘 색을 바꾸고 알린다(같으면 false).
    Result<bool> SetIconColor(LinearColor color) noexcept;

    const Text& Name() const noexcept;
    int32 Quantity() const noexcept;
    LinearColor IconColor() const noexcept;

private:
    ROCKS_PROPERTY(Name = "name", Notify) Text name_;
    ROCKS_PROPERTY(Name = "quantity", Notify) int32 quantity_ = 0;
    ROCKS_PROPERTY(Name = "iconColor", Notify) LinearColor iconColor_;
};

} // namespace rocks::inventory_sample
