#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <PlantGraphExport/PlantExportItem.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks::ui {

class CheckBox;
class Element;
class HorizontalStack;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::plant {

// 내보내기 창의 줄 하나다(Docs/Design/Foliage 21.7절): 체크, 만들 경로, 내용, 상태이고 막혔으면
// 그 아래에 까닭이 붙는다.
//
// 사용 예:
//   PlantExportRow row(allocator, shaper);
//   if (auto built = row.Build(item, true); !built) { ... }
//   list->TryAddSlot(row.Root(), ui::Auto);
//   row.ShowChecked(item);              // 검사가 끝난 항목
//
// UI 스레드 전용이다.
class PlantExportRow {
public:
    PlantExportRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~PlantExportRow() noexcept;

    PlantExportRow(PlantExportRow&&) noexcept;
    PlantExportRow& operator=(PlantExportRow&&) noexcept;

    // item의 노드의 줄을 만든다. 상태는 아직 비었다. isWanted면 쓸 것이 있을 때 체크해 둔다.
    // onChanged는 사람이 체크를 바꾼 뒤 부른다. 오류: 할당과 글자 셰이핑의 오류.
    Result<void> Build(const PlantExportItem& item, bool isWanted,
                       Delegate<void(ui::CheckState)>&& onChanged) noexcept;

    // 검사한 결과를 보인다. 막힌 것은 체크할 수 없다.
    Result<void> ShowChecked(const PlantExportItem& item) noexcept;
    // 쓴 결과를 보인다. 고르지 않은 것은 검사한 결과가 남는다.
    Result<void> ShowWritten(const PlantExportItem& item) noexcept;
    // 지금 하는 것과 기다리는 것이다.
    Result<void> ShowBusy(bool isChecking) noexcept;
    Result<void> ShowWaiting() noexcept;

    // 도는 동안 체크를 바꾸지 못하게 한다.
    void SetLocked(bool isLocked) noexcept;

    bool IsFor(const PlantExportItem& item) const noexcept {
        return node_ == item.node && isSheet_ == item.IsBarkSheet();
    }

    // 바뀐 것이 없는지다. 그래도 사람이 체크하면 다시 쓴다.
    bool IsUnchanged() const noexcept {
        return isUnchanged_;
    }

    Guid Node() const noexcept {
        return node_;
    }

    bool IsChosen() const noexcept;

    // 막히지 않아 체크할 수 있는지다. 잠갔어도 참이다.
    bool CanChoose() const noexcept {
        return canChoose_;
    }

    SharedPtr<ui::Element> Root() const noexcept;

    // --- 시험용
    ui::CheckBox* Check() const noexcept {
        return check_.Get();
    }
    ui::TextLabel* StateLabel() const noexcept {
        return state_.Get();
    }
    // 까닭이 없으면 null이다.
    ui::TextLabel* ReasonLabel() const noexcept {
        return reason_.Get();
    }
    // 메시가 고쳐졌다는 글이다. 보인 적이 없으면 null이다.
    ui::TextLabel* EditedLabel() const noexcept {
        return edited_.Get();
    }

private:
    Result<SharedPtr<ui::TextLabel>> AddColumn(ui::HorizontalStack& line, const Text& text,
                                               float width) noexcept;
    Result<void> ShowState(const Text& text, bool isProblem) noexcept;
    Result<void> ShowReason(const PlantExportItem& item) noexcept;
    // 줄 아래의 글 하나다. 처음 보일 때 만든다.
    Result<void> ShowNote(SharedPtr<ui::TextLabel>& label, const Text& text, bool isShown,
                          ui::ThemeSlot color) noexcept;
    Result<void> ShowContent(const PlantExportItem& item) noexcept;
    Result<void> ShowPath(const PlantExportItem& item) noexcept;

    Allocator* allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::VerticalStack> root_;
    SharedPtr<ui::CheckBox> check_;
    SharedPtr<ui::TextLabel> path_;
    SharedPtr<ui::TextLabel> content_;
    SharedPtr<ui::TextLabel> state_;
    SharedPtr<ui::TextLabel> reason_;
    SharedPtr<ui::TextLabel> edited_;
    Guid node_{};
    bool isSheet_ = false;
    bool isWanted_ = false;
    // 막히지 않아 체크할 수 있다.
    bool canChoose_ = false;
    bool isUnchanged_ = false;
};

} // namespace rocks::plant
