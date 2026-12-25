#include "KeyboardShortcutsView.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Controls/CommandBindingTable.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::editor {

namespace {

// 표 둘레 여백이다(위·왼쪽·오른쪽).
constexpr float KeyboardShortcutsMargin = 4.0f;

} // namespace

KeyboardShortcutsView::KeyboardShortcutsView(Allocator& allocator, EditorCommands& commands,
                                             SharedPtr<ui::TextShaper> shaper,
                                             ui::Platform platform) noexcept
    : ui::Element(allocator), allocator_(allocator), commands_(commands), shaper_(Move(shaper)),
      platform_(platform) {
}

KeyboardShortcutsView::~KeyboardShortcutsView() noexcept {
    if (listening_) {
        commands_.RemoveListener(*this);
    }
}

Result<void> KeyboardShortcutsView::Initialize() noexcept {
    if (listening_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = commands_.AddListener(*this); !added) {
        return added;
    }

    listening_ = true;
    auto table = BuildTable();
    Result<void> placed =
        table ? ReplaceTable(Move(table.Value())) : Result<void>::Failure(table.Error());
    if (!placed) {
        commands_.RemoveListener(*this);
        listening_ = false;
    }

    return placed;
}

Vec2 KeyboardShortcutsView::ComputeDesiredSize(float) const noexcept {
    return table_ ? table_->GetDesiredSize() +
                        Vec2{KeyboardShortcutsMargin * 2, KeyboardShortcutsMargin}
                  : Vec2{};
}

Result<void> KeyboardShortcutsView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!table_) {
        return Result<void>::Success();
    }

    // 검색 상자가 탭 가장자리에 붙지 않게 위·양옆을 띄운다(목록은 바닥까지 간다).
    const Vec2 size{math::Max(geometry.size.x - KeyboardShortcutsMargin * 2, 0.0f),
                    math::Max(geometry.size.y - KeyboardShortcutsMargin, 0.0f)};
    return table_->ArrangeIfNeeded(geometry.MakeChild(
        size, {1, 0, 0, 1, KeyboardShortcutsMargin, KeyboardShortcutsMargin}, {}, {}));
}

void KeyboardShortcutsView::OnCommandSetsChanged(EditorCommands&) noexcept {
    // 옛 표는 놓인 셋을 가리킬 수 있어 먼저 뗀다(새 표 짓기가 실패해도 남기지 않는다).
    (void)ReplaceTable({});
    auto table = BuildTable();
    Result<void> placed =
        table ? ReplaceTable(Move(table.Value())) : Result<void>::Failure(table.Error());
    if (!placed) {
        Log::Error(
            LogEditorFramework,
            "The Keyboard Shortcuts table could not be rebuilt ({Error}); the panel is empty",
            ErrorCodeName(placed.Error()));
    }
}

Result<SharedPtr<ui::CommandBindingTable>> KeyboardShortcutsView::BuildTable() noexcept {
    using TableResult = Result<SharedPtr<ui::CommandBindingTable>>;
    const usize count = commands_.SetCount();
    if (count == 0) {
        return TableResult::Success({});
    }

    Array<const ui::CommandSet*> sets(allocator_);
    if (auto reserved = sets.TryReserve(count); !reserved) {
        return TableResult::Failure(reserved.Error());
    }

    for (usize index = 0; index < count; ++index) {
        if (auto pushed = sets.TryPushBack(commands_.SetAt(index).set); !pushed) {
            return TableResult::Failure(pushed.Error());
        }
    }

    auto table =
        SharedPtr<ui::CommandBindingTable>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!table) {
        return TableResult::Failure(table.Error());
    }

    if (auto ready = table.Value()->Initialize(ui::NormalFontSize, commands_.Bindings(),
                                               sets.View(), KeyboardShortcutsNameMinWidth);
        !ready) {
        return TableResult::Failure(ready.Error());
    }

    return TableResult::Success(Move(table.Value()));
}

Result<void>
KeyboardShortcutsView::ReplaceTable(SharedPtr<ui::CommandBindingTable> table) noexcept {
    if (table_) {
        (void)RemoveChild(*table_);
        table_ = {};
    }

    if (table) {
        if (auto added = TryAddChild(table); !added) {
            InvalidateLayout();
            return added;
        }

        table_ = Move(table);
    }

    InvalidateLayout();
    return Result<void>::Success();
}

} // namespace rocks::editor
