#include "EditorBudgetScene.h"

#include <Core/Text/StringBuilder.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui::budget {

EditorBudgetScene::EditorBudgetScene(Allocator& allocator) noexcept
    : allocator_(allocator), parts_(allocator) {
}

EditorBudgetScene::~EditorBudgetScene() noexcept {
    // 격자·트리가 원본을 빌리므로 내용을 먼저 놓는다(창에서 떼어 낸 뒤 — 실행기 몫).
    root_.Reset();
    status_.Reset();
    parts_.Release();
}

StringView EditorBudgetScene::CaseName(uint32) const noexcept {
    return "Editor";
}

Result<SharedPtr<Element>> EditorBudgetScene::Build(BudgetSceneContext& context, uint32) noexcept {
    Allocator& allocator = context.allocator;
    font_ = &context.font;
    auto root = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto split = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto status = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!root || !split || !status) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto menu = parts_.MakeMenuBar(context);
    if (!menu) {
        return menu;
    }

    auto tools = parts_.MakeToolBar(context);
    if (!tools) {
        return tools;
    }

    auto source = parts_.MakeTreeSource(context);
    if (!source) {
        return Result<SharedPtr<Element>>::Failure(source.Error());
    }

    auto tree = SharedPtr<TreeView>::TryMake(allocator, allocator, source.Value());
    if (!tree) {
        return Result<SharedPtr<Element>>::Failure(tree.Error());
    }

    auto grid = parts_.MakeGrid(context);
    if (!grid) {
        return grid;
    }

    auto log = parts_.MakeLog(context);
    if (!log) {
        return log;
    }

    Result<void> made = tree.Value()->SetRowHeight(EditorBudgetRowHeight);
    if (made) {
        made = tree.Value()->ExpandAll();
    }

    split.Value()->SetOrientation(StackDirection::Horizontal);
    if (made) {
        made = split.Value()->AddSlot(tree.Value(), {.value = EditorBudgetTreeShare});
    }

    if (made) {
        made = split.Value()->AddSlot(grid.Value(), {.value = EditorBudgetGridShare});
    }

    if (made) {
        made = split.Value()->AddSlot(log.Value(), {.value = EditorBudgetLogShare});
    }

    if (made) {
        made = font_->SetText(*status.Value(), "Ready", BudgetFont);
    }

    if (made) {
        made = root.Value()->TryAddSlot(menu.Value(), {});
    }

    if (made) {
        made = root.Value()->TryAddSlot(tools.Value(), {});
    }

    if (made) {
        made = root.Value()->TryAddSlot(split.Value(), {.rule = StackSizeRule::Fill});
    }

    if (made) {
        made = root.Value()->TryAddSlot(status.Value(), {});
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    status_ = status.Value();
    root_ = root.Value();
    return Result<SharedPtr<Element>>::Success(root_);
}

ListView* EditorBudgetScene::CountedView() const noexcept {
    return parts_.LogList();
}

BudgetTargets EditorBudgetScene::Targets() const noexcept {
    return {.gameUi = EditorBudgetGameUiTarget,
            .laneUi = EditorBudgetLaneUiTarget,
            .gpu = EditorBudgetGpuTarget};
}

Result<void> EditorBudgetScene::Update(uint64 frame) noexcept {
    if (!status_ || font_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto updated = parts_.Update(frame); !updated) {
        return updated;
    }

    StringBuilder<> status(allocator_);
    if (auto written = status.TryAppendFormat("Frame {}", frame); !written) {
        return written;
    }

    return font_->SetText(*status_, status.View(), BudgetFont);
}

} // namespace rocks::ui::budget
