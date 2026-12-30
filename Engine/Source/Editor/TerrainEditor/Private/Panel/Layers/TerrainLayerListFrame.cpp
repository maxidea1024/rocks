// 지형 패널에 있는 줄 목록의 바탕(Docs/Design/Terrain 8.10.5절, 8.11.3절): 줄 붙이기, 메뉴의 자리,
// 이름 고치기의 시작.
#include "TerrainLayerListFrame.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks {

namespace {

constexpr float LayerListSpacing = 2.0f;

} // namespace

TerrainLayerListFrame::TerrainLayerListFrame(Allocator& allocator) noexcept
    : ui::Overlay(allocator), allocator_(allocator) {
}

TerrainLayerListFrame::~TerrainLayerListFrame() noexcept {
    if (menu_) {
        menu_->DisconnectMenu();
    }
}

Result<void> TerrainLayerListFrame::Initialize() noexcept {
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
            ui::MenuAnchor::MenuFactory::CreateRaw(this, &TerrainLayerListFrame::CallMakeMenu));
    }

    return made;
}

Result<void> TerrainLayerListFrame::AttachRow(const SharedPtr<ui::Element>& row) noexcept {
    return stack_->TryAddSlot(row, ui::Auto);
}

void TerrainLayerListFrame::DetachRow(ui::Element& row) noexcept {
    (void)stack_->RemoveSlot(row);
}

// --- 이름 고치기

void TerrainLayerListFrame::ScheduleRename() noexcept {
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>();
    if (renameTimer_ || app == nullptr || !self) {
        return;
    }

    auto timer =
        app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda([this](double) noexcept {
                                 // 타이머 콜백 안에서 토큰을 놓아도 된다.
                                 renameTimer_.Reset();
                                 StartRename();
                             }));
    if (!timer) {
        Log::Warning(LogTerrainEditor, "The name of a terrain layer could not be edited: {Error}",
                     ErrorCodeName(timer.Error()));
        ForgetRename();
        return;
    }

    renameTimer_ = Move(timer.Value());
}

Result<void> TerrainLayerListFrame::Arrange(const ui::Geometry& geometry) noexcept {
    auto arranged = Overlay::Arrange(geometry);
    if (arranged && WaitsForRename()) {
        ScheduleRename();
    }

    return arranged;
}

// --- 메뉴

void TerrainLayerListFrame::OpenMenuAt(const ui::PointerEvent& event) noexcept {
    ui::AffineTransform2D inverse;
    const Vec2 local =
        GetGeometry().render.TryInverse(inverse) ? inverse.Apply(event.position) : Vec2{};
    if (auto opened = menu_->OpenAt(local, event.userId, ui::FocusCause::Pointer); !opened) {
        Log::Warning(LogTerrainEditor, "The terrain layer menu could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
