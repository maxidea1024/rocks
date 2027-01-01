#pragma once

#include "AnimationCompositionWorkspace.h"

#include <Animation/Composition/AnimationLinkMethod.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorFramework/Dialogs/EditorQuestion.h>
#include <Localization/Text.h>

namespace rocks {

struct AnimationSlotGroup;

} // namespace rocks

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionCommands;

// 슬롯 줄에 하는 일과 그 메뉴다(Docs/Design/AnimationComposition 13.8.2, 13.14.6절). 어느 것이든
// 실행 취소 한 단계이고, 할 수 없으면 아무것도 바꾸지 않는다. track은 줄의
// 번호(AnimationCompositionEdits::TrackNumber)이고, 없어진 번호면 아무 일도 하지 않는다.
// AnimationCompositionCommands의 멤버다. 메뉴 항목이 창보다 오래 남을 수 있어 항목은 그것을 약하게
// 가리킨다. UI 스레드 전용이다.
class AnimationCompositionSlotCommands final {
public:
    // owner는 이 객체를 멤버로 가진 것이고, workspace는 그것의 것이다. 비워지면(놓인 창) 아무 일도
    // 하지 않는다.
    AnimationCompositionSlotCommands(Allocator& allocator, AnimationCompositionCommands& owner,
                                     const AnimationCompositionWorkspace& workspace) noexcept;

    // 줄의 메뉴다: Slot Name, New Slot, Duplicate Slot, Delete Slot, Preview Slot(미리 보기가
    // 있을 때), Set as Root Motion Source.
    void FillTrackMenu(ui::MenuBuilder& menu, uint32 track) noexcept;
    // New Slot 하나다.
    void FillNewSlot(ui::MenuBuilder& menu) noexcept;
    // Slot Manager 하나다. track은 메뉴를 연 줄이고, 없으면 탭만 연다.
    void FillSlotManager(ui::MenuBuilder& menu, Optional<uint32> track) noexcept;
    // Set Elements to와, 줄이 둘 이상이면 Link All Elements to Slot이다.
    void FillElementLinks(ui::MenuBuilder& menu) noexcept;

    void SetSlot(uint32 track, Name slot) noexcept;
    void Add(Name slot) noexcept;
    // 지금 그룹의 남은 첫 슬롯에 세그먼트를 복사한 줄을 만든다.
    void Duplicate(uint32 track) noexcept;
    // 동기 마커를 주는 줄이면 먼저 묻는다.
    void Remove(uint32 track) noexcept;
    void MoveToFront(uint32 track) noexcept;
    void SetLinkMethods(AnimationLinkMethod method) noexcept;
    void LinkToSlot(Name slot) noexcept;
    // 그 줄의 슬롯을 Slot Manager에서 보인다.
    void OpenManager(Optional<uint32> track) noexcept;

    // 물음을 답 없이 닫는다.
    void CancelQuestion() noexcept;

private:
    // 방금 더한 마지막 줄을 보인다.
    void ShowLastTrack() noexcept;

    // 메뉴를 채울 때 떠 둔 슬롯 목록이다. 항목들이 함께 쥔다.
    struct Choices;

    // 읽지 못하면 비어 있고 Warning이다.
    Result<SharedPtr<Choices>> ReadChoices() const noexcept;
    // 지금 그룹이다: 첫 줄의 슬롯이 든 그룹, 없으면 DefaultGroup이다.
    const AnimationSlotGroup* FindGroup(const Choices& choices) const noexcept;
    bool IsUsed(Name slot) const noexcept;
    Optional<Name> FindFreeSlot() const noexcept;
    bool CanEdit() const noexcept;

    Result<void> FillSlotNames(ui::MenuBuilder& menu, uint32 track) noexcept;
    Result<void> FillGroupSlots(ui::MenuBuilder& menu) noexcept;
    Result<void> FillLinkMethods(ui::MenuBuilder& menu) noexcept;
    Result<void> FillLinkSlots(ui::MenuBuilder& menu) noexcept;
    // 메뉴의 슬롯 이름이다. 고르면 문제가 되는 슬롯에는 까닭이 붙는다.
    Text SlotLabel(const AnimationSlotGroup& group, const AnimationSlotGroup* current, Name slot,
                   uint32 track) const noexcept;
    // 동기 마커를 주는 줄인지다.
    bool GivesSyncMarkers(uint32 track) const noexcept;
    void RemoveNow(uint32 track) noexcept;

    Allocator& allocator_;
    AnimationCompositionCommands& owner_;
    const AnimationCompositionWorkspace& workspace_;
    EditorQuestion question_;
};

} // namespace rocks::editor
