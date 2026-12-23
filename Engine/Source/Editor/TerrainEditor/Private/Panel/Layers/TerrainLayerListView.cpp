// Target Layers의 목록(Docs/Design/Terrain 8.10.5절): 줄 맞추기, 이름 고치기의 시작, 메뉴의 자리.
#include "TerrainLayerListView.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerEntry.h"
#include "../../Layers/TerrainLayerList.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../TerrainEditorLog.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerMenu.h"
#include "TerrainLayerRow.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks {

namespace {

constexpr float LayerListSpacing = 2.0f;

} // namespace

TerrainLayerListView::TerrainLayerListView(Allocator& allocator,
                                           SharedPtr<TerrainLayerCommands> commands,
                                           TerrainLayerTarget target) noexcept
    : ui::Overlay(allocator), allocator_(allocator), commands_(Move(commands)), target_(target) {
}

TerrainLayerListView::~TerrainLayerListView() noexcept {
    if (menu_) {
        menu_->DisconnectMenu();
    }
}

Result<void> TerrainLayerListView::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!stack || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto made = stack.Value()->SetSpacing(LayerListSpacing);
    if (made) {
        made = TryAddSlot(stack.Value(), 0);
    }

    if (made) {
        made = TryAddSlot(menu.Value(), 1);
    }

    if (made) {
        stack_ = stack.Value();
        menu_ = menu.Value();
        menu_->SetMenuFactory(
            ui::MenuAnchor::MenuFactory::CreateRaw(this, &TerrainLayerListView::MakeMenu));
    }

    return made;
}

// --- 줄

SharedPtr<TerrainLayerRow> TerrainLayerListView::FindRow(Name layer) const noexcept {
    for (const SharedPtr<TerrainLayerRow>& row : rows_) {
        if (row->Layer() == layer) {
            return row;
        }
    }

    return {};
}

Result<SharedPtr<TerrainLayerRow>> TerrainLayerListView::MakeRow(Name layer) noexcept {
    auto row = SharedPtr<TerrainLayerRow>::TryMake(allocator_, allocator_, *this, commands_,
                                                   target_, layer);
    auto made = row ? row.Value()->Initialize() : Result<void>::Failure(row.Error());
    return made ? Move(row) : Result<SharedPtr<TerrainLayerRow>>::Failure(made.Error());
}

Result<void> TerrainLayerListView::CollectRows(Array<SharedPtr<TerrainLayerRow>>& out) noexcept {
    if (target_ != TerrainLayerTarget::Weight) {
        SharedPtr<TerrainLayerRow> only = FindRow({});
        if (!only) {
            auto made = MakeRow({});
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            only = made.Value();
        }

        return out.TryPushBack(Move(only));
    }

    TerrainEditMode* mode = commands_->Mode();
    if (mode == nullptr) {
        return Result<void>::Success();
    }

    for (const TerrainLayerEntry& entry : mode->LayerList().Entries()) {
        if (!entry.isShown) {
            continue;
        }

        SharedPtr<TerrainLayerRow> row = FindRow(entry.layer);
        if (!row) {
            auto made = MakeRow(entry.layer);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            row = made.Value();
        }

        if (auto synced = row->Sync(entry); !synced) {
            return synced;
        }

        if (auto added = out.TryPushBack(Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainLayerListView::ShowRows(Array<SharedPtr<TerrainLayerRow>>&& rows) noexcept {
    usize kept = 0;
    while (kept < rows_.Size() && kept < rows.Size() && rows_[kept] == rows[kept]) {
        ++kept;
    }

    for (usize index = kept; index < rows_.Size(); ++index) {
        (void)stack_->RemoveSlot(*rows_[index]);
    }

    auto shown = Result<void>::Success();
    usize count = kept;
    while (shown && count < rows.Size()) {
        shown = stack_->TryAddSlot(rows[count], ui::Auto);
        count += shown ? 1 : 0;
    }

    // 붙이지 못한 줄은 버린다. 다음 Sync가 다시 만든다.
    while (rows.Size() > count) {
        (void)rows.TryPopBack();
    }

    rows_ = Move(rows);
    return shown;
}

void TerrainLayerListView::Sync() noexcept {
    if (!stack_) {
        return;
    }

    Array<SharedPtr<TerrainLayerRow>> rows(TerrainAllocator());
    const Result<void> collected = CollectRows(rows);
    const Result<void> shown = ShowRows(Move(rows));
    if (!collected || !shown) {
        Log::Error(LogTerrainEditor,
                   "The terrain layer list could not be shown completely: {Error}",
                   ErrorCodeName(!collected ? collected.Error() : shown.Error()));
    }

    const Name renamed = commands_->PendingRename();
    if (renamed.IsNone()) {
        return;
    }

    if (FindRow(renamed)) {
        ScheduleRename();
    } else if (commands_->Find(renamed) != nullptr) {
        // 걸러져 보이지 않는다. 나중에 보일 때 갑자기 고치기 시작하지 않게 잊는다.
        commands_->ForgetRename();
    }
}

// --- 이름 고치기

void TerrainLayerListView::ScheduleRename() noexcept {
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>();
    if (renameTimer_ || app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { StartRename(); }));
    if (!timer) {
        Log::Warning(LogTerrainEditor, "The name of a terrain layer could not be edited: {Error}",
                     ErrorCodeName(timer.Error()));
        commands_->ForgetRename();
        return;
    }

    renameTimer_ = Move(timer.Value());
}

void TerrainLayerListView::StartRename() noexcept {
    // 타이머 콜백 안에서 토큰을 놓아도 된다.
    renameTimer_.Reset();
    const SharedPtr<TerrainLayerRow> row = FindRow(commands_->PendingRename());
    commands_->ForgetRename();
    if (row && target_ == TerrainLayerTarget::Weight) {
        row->BeginRename();
    }
}

Result<void> TerrainLayerListView::Arrange(const ui::Geometry& geometry) noexcept {
    auto arranged = Overlay::Arrange(geometry);
    if (arranged && FindRow(commands_->PendingRename()) && !commands_->PendingRename().IsNone()) {
        ScheduleRename();
    }

    return arranged;
}

// --- 메뉴

void TerrainLayerListView::OpenMenu(TerrainLayerTarget target, Name layer,
                                    const ui::PointerEvent& event) noexcept {
    menuTarget_ = target;
    menuLayer_ = layer;
    ui::AffineTransform2D inverse;
    const Vec2 local =
        GetGeometry().render.TryInverse(inverse) ? inverse.Apply(event.position) : Vec2{};
    if (auto opened = menu_->OpenAt(local, event.userId, ui::FocusCause::Pointer); !opened) {
        Log::Warning(LogTerrainEditor, "The terrain layer menu could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

Result<SharedPtr<ui::Element>> TerrainLayerListView::MakeMenu() noexcept {
    return MakeTerrainLayerMenu(allocator_, *this);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
