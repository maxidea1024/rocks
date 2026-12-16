#include "GameBudgetScene.h"

#include <Core/Text/StringBuilder.h>
#include <UiCore/Brush.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Layout/UniformGrid.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui::budget {

namespace {

constexpr uint32 GameBudgetCellCount = GameBudgetColumns * GameBudgetRows;
// 아이콘 크기(논리 화소)와 아이콘이다(UiDemo가 등록한 엔진 UI 이미지).
constexpr Vec2 GameBudgetIconSize{16, 16};
constexpr StringView GameBudgetIconPath = "Common/Image";
// 진행률은 갱신 번호를 이 수로 나눈 나머지 비율이다(0–100%).
constexpr uint64 GameBudgetProgressSteps = 101;
constexpr float GameBudgetPercent = 100.0f;

Result<SharedPtr<TextLabel>> MakeGameBudgetLabel(Allocator& allocator, FontText& font,
                                                 StringView text) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label) {
        return label;
    }

    if (auto set = font.SetText(*label.Value(), text, BudgetFont); !set) {
        return Result<SharedPtr<TextLabel>>::Failure(set.Error());
    }

    return label;
}

} // namespace

GameBudgetScene::GameBudgetScene(Allocator& allocator) noexcept
    : allocator_(allocator), cells_(allocator) {
}

StringView GameBudgetScene::CaseName(uint32) const noexcept {
    return "Game";
}

Result<SharedPtr<Element>> GameBudgetScene::Build(BudgetSceneContext& context, uint32) noexcept {
    Allocator& allocator = context.allocator;
    font_ = &context.font;
    updates_ = 0;
    cells_.Clear();
    if (auto reserved = cells_.TryReserve(GameBudgetCellCount); !reserved) {
        return Result<SharedPtr<Element>>::Failure(reserved.Error());
    }

    auto grid = SharedPtr<UniformGrid>::TryMake(allocator, allocator);
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    for (uint32 index = 0; index < GameBudgetCellCount; ++index) {
        auto cell = MakeCell(context, index);
        if (!cell) {
            return cell;
        }

        if (auto added = grid.Value()->TryAddSlot(cell.Value(), index / GameBudgetColumns,
                                                  index % GameBudgetColumns);
            !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(grid.Value());
}

Result<SharedPtr<Element>> GameBudgetScene::MakeCell(BudgetSceneContext& context,
                                                     uint32 index) noexcept {
    Allocator& allocator = context.allocator;
    StringBuilder<> name(allocator);
    if (auto written = name.TryAppendFormat("Unit {}", index); !written) {
        return Result<SharedPtr<Element>>::Failure(written.Error());
    }

    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto title = MakeGameBudgetLabel(allocator, context.font, name.View());
    auto value = MakeGameBudgetLabel(allocator, context.font, "0");
    auto bar = SharedPtr<ProgressBar>::TryMake(allocator, allocator);
    auto icon = SharedPtr<Image>::TryMake(allocator, allocator);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    if (!stack || !title || !value || !bar || !icon || !button) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    // 아이콘은 단추 안에 둔 글 없는 아이콘 단추다. 단추는 칸 왼쪽에 제 크기로 둔다 — 세로 스택의
    // 기본 Fill 정렬이면 단추와 아이콘이 칸 너비로 늘어난다.
    Result<void> made = icon.Value()->SetBrush(
        Brush::Vector(VectorImageKey::FromPath(GameBudgetIconPath), GameBudgetIconSize));
    if (made) {
        made = button.Value()->TryAddChild(icon.Value());
    }

    const SharedPtr<Element> parts[] = {title.Value(), value.Value(), bar.Value()};
    for (const SharedPtr<Element>& part : parts) {
        if (made) {
            made = stack.Value()->TryAddChild(part);
        }
    }

    if (made) {
        made = stack.Value()->TryAddSlot(button.Value(),
                                         StackSlot{.alignment = StackAlignment::Start});
    }

    if (made) {
        made = cells_.TryPushBack({value.Value(), bar.Value()});
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<Element>>::Success(stack.Value());
}

Result<void> GameBudgetScene::Update(uint64 frame) noexcept {
    // 프레임 frame이 끝날 때까지의 누적 갱신 수(초당 100, 60 Hz)다 — 나머지는 다음 프레임으로 간다.
    const uint64 target = (frame + 1) * GameBudgetUpdatesPerSecond / BudgetFramesPerSecond;
    if (font_ == nullptr || cells_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (; updates_ < target; ++updates_) {
        Cell& cell = cells_[static_cast<usize>(updates_ % cells_.Size())];
        StringBuilder<> text(allocator_);
        if (auto written = text.TryAppendFormat("{}", updates_); !written) {
            return written;
        }

        if (auto set = font_->SetText(*cell.value, text.View(), BudgetFont); !set) {
            return set;
        }

        const float percent = static_cast<float>(updates_ % GameBudgetProgressSteps);
        if (auto set = cell.bar->SetValue(percent / GameBudgetPercent); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

usize GameBudgetScene::ExpectedPaintingElements() const noexcept {
    return static_cast<usize>(GameBudgetCellCount) * GameBudgetElementsPerCell;
}

BudgetTargets GameBudgetScene::Targets() const noexcept {
    return {.gameUi = GameBudgetGameUiTarget,
            .laneUi = GameBudgetLaneUiTarget,
            .gpu = GameBudgetGpuTarget};
}

} // namespace rocks::ui::budget
