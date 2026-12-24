#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Lists/IUserObjectListEntry.h>

namespace rocks::conversation_sample {

// 대화 선택지 목록의 엔트리 controller다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.09-Uh4Design.ko.md 53.9.5절 9항 — UE IUserObjectListEntry를 구현한 엔트리 위젯). 엔트리
// 에셋(W_ConversationChoice)의 루트 BorderWidget `Selection`의 tint로 선택을 보인다(고름
// ConversationChoiceSelectedTint, 아님 ConversationChoiceNormalTint). 글자는 `Choice` 슬롯의 결합이
// 채우므로 controller는 항목 값을 읽지 않는다. 반납되면 고르지 않은 모양으로 되돌린다(목록은 반납한
// 행에 선택 해제를 알리지 않는다 — UE NativeOnEntryReleased).
//
// 사용 예(목록 Widget이 부른다 — 코드가 직접 부르지 않는다):
//   entry.OnListItemObjectSet(item);       // 새 항목
//   entry.OnItemSelectionChanged(true);    // 테두리 강조
//
// 스레드: 게임 lane(창 스레드)이다.
ROCKS_CLASS()
class ROCKS_UICONVERSATIONSAMPLE_API ConversationChoiceEntry : public ui::UserWidget,
                                                               public ui::IUserObjectListEntry {
    ROCKS_GENERATED_BODY()

public:
    explicit ConversationChoiceEntry(Allocator& allocator) noexcept;

    void OnListItemObjectSet(ObjectHandle item) noexcept override;
    void OnItemSelectionChanged(bool selected) noexcept override;
    void OnEntryReleased() noexcept override;

    // 지금 항목(반납 뒤 빈 handle)과 선택 표시 여부다.
    ObjectHandle Item() const noexcept;
    bool ShowsSelection() const noexcept;

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    // 선택 테두리 tint를 selected에 맞춘다(테두리가 없으면 Error 로그 한 번).
    void ApplySelection(bool selected) noexcept;

    ROCKS_NATIVE() ObjectRegistry* objects_ = nullptr;
    ROCKS_NATIVE() ObjectHandle item_;
    ROCKS_NATIVE() bool selected_ = false;
    ROCKS_NATIVE() bool missingSelectionLogged_ = false;
};

} // namespace rocks::conversation_sample
