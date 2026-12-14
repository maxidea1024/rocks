#include "OutlinerView.h"
#include "OutlinerViewWarnings.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Outliner 빈 화면 몫이다(Docs/Design/RocksStrata 38장 STD207·세부 6): 레벨이 없을 때 안내 글
// 아래에 셸 창 명령 New Level...·Open Level... 단추를 둔다.
namespace rocks::editor {

namespace {

// 빈 화면 단추가 부르는 셸 창 명령이다(File 메뉴 순서).
constexpr Guid OutlinerEmptyCommandIds[] = {MainFrameNewLevelCommand, MainFrameOpenLevelCommand};

} // namespace

void OutlinerView::SetMainFrameCommands(SharedPtr<const ui::CommandList> commands) noexcept {
    if (initialized_) {
        Log::Warning(LogLevelEditor,
                     "The Outliner main frame commands are set after Initialize; they are ignored");
        return;
    }

    mainFrameCommands_ = Move(commands);
}

Result<void> OutlinerView::BuildEmptyArea() noexcept {
    auto area = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!area || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    emptyArea_ = area.Value();
    emptyRow_ = row.Value();
    emptyButtons_.Clear();
    // 테마 값은 ApplyStyles가 다시 준다(붙기 전에는 기본 단계 값).
    const float gap = DefaultMetricValue(ui::CustomDialogButtonGapMetric);
    Result<void> built = emptyArea_->TryAddSlot(empty_, {.alignment = ui::StackAlignment::Center});
    if (built && mainFrameCommands_) {
        for (const Guid id : OutlinerEmptyCommandIds) {
            built = AddEmptyAction(id);
            if (!built) {
                break;
            }
        }

        if (built && !emptyButtons_.IsEmpty()) {
            built = emptyArea_->TryAddSlot(
                emptyRow_, {.before = gap, .alignment = ui::StackAlignment::Center});
        }
    }

    if (built) {
        ApplyEmptySpacing(gap);
        built = TryAddChild(emptyArea_);
    }

    return built;
}

Result<void> OutlinerView::AddEmptyAction(Guid id) noexcept {
    // 정의는 셸이 등록한다 — 없으면 계약 위반이라 크게 남기고 그 단추만 뺀다.
    const ui::CommandInfo* info = mainFrameCommands_->Definitions().Find(id);
    if (info == nullptr) {
        Log::Error(LogLevelEditor,
                   "The Outliner empty view found no definition for the main frame command {Id}",
                   id);
        return Result<void>::Success();
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_, info->label, ui::NormalFontSize);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!label || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 목록은 셸이 쥔다(셸 수명 — 이 보기보다 오래 산다). 단추는 Initialize 때의 목록을 잡는다.
    const ui::CommandList* commands = mainFrameCommands_.Get();
    Result<void> built = button.Value()->Construct(ui::Button::Args{
        .content = label.Value(),
        .onClicked = Delegate<void()>::CreateLambda([commands, id]() noexcept {
            if (!commands->Execute(id)) {
                Log::Warning(LogLevelEditor,
                             "The Outliner empty view could not run the main frame command {Id}",
                             id);
            }
        })});
    if (built) {
        built = button.Value()->BindEnabled(Delegate<bool()>::CreateLambda(
            [commands, id]() noexcept { return commands->IsEnabled(id); }));
    }

    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, info->description);
    }

    if (built) {
        built = emptyRow_->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = emptyButtons_.TryPushBack(button.Value());
    }

    return built;
}

void OutlinerView::ApplyEmptySpacing(float gap) noexcept {
    if (!emptyArea_ || !emptyRow_) {
        return;
    }

    // 단추 줄 위와 단추 사이 간격이다(CustomDialog.ButtonGap 테마 값 — 38장 세부 6).
    const auto update = [](ui::StackPanel& panel, const ui::Element& child, float before) noexcept {
        const ui::StackSlot* slot = panel.FindSlotLayout(child);
        if (slot == nullptr || slot->before == before) {
            return;
        }

        ui::StackSlot next = *slot;
        next.before = before;
        WarnOutlinerFailure(panel.SetSlotLayout(child, next), "space the empty view");
    };
    if (!emptyButtons_.IsEmpty()) {
        update(*emptyArea_, *emptyRow_, gap);
    }

    for (usize at = 1; at < emptyButtons_.Size(); ++at) {
        update(*emptyRow_, *emptyButtons_[at], gap);
    }
}

bool OutlinerView::CheckEmptyArea() const noexcept {
    if (!mainFrameCommands_) {
        return emptyButtons_.IsEmpty();
    }

    constexpr usize expected = sizeof(OutlinerEmptyCommandIds) / sizeof(OutlinerEmptyCommandIds[0]);
    if (emptyButtons_.Size() != expected) {
        return false;
    }

    // 단추 켜짐은 명령 묶음이다. 값은 보이는 동안만 갱신되므로(속성 갱신은 보이는 트리만 돈다)
    // 빈 자리가 보일 때 지금 갱신한 값을 명령과 비교한다.
    for (usize at = 0; at < expected; ++at) {
        if (!emptyButtons_[at]->HasEnabledBinding()) {
            return false;
        }
    }

    if (emptyArea_->GetVisibility() == ui::Visibility::Collapsed) {
        return true;
    }

    emptyArea_->UpdateBoundAttributes();
    for (usize at = 0; at < expected; ++at) {
        if (emptyButtons_[at]->IsEnabled() !=
            mainFrameCommands_->IsEnabled(OutlinerEmptyCommandIds[at])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor
