#include "LevelViewportTryoutBar.h"

#include "../LevelEditorLog.h"
#include "LevelViewportToolbar.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportViewCommands.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>

// Tryout 동안의 레벨 viewport 툴바 줄이다(Docs/Design/RocksStrata 53.5d절).
namespace rocks::editor {

namespace {

// 마우스 안내의 좌우 여백이다(UE PIEDetachHint의 왼쪽 여백 8).
constexpr float TryoutBarHintMargin = 8.0f;

} // namespace

LevelViewportTryoutBar::LevelViewportTryoutBar(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), context_{this} {
    SetVisibility(ui::Visibility::Collapsed);
}

LevelViewportTryoutBar::~LevelViewportTryoutBar() noexcept = default;

Result<void> LevelViewportTryoutBar::Initialize(const LevelViewportTryoutBarArgs& args) noexcept {
    if (!args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (host_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    const ui::CommandSet* set =
        args_.commands != nullptr ? args_.commands->FindSet(EditorViewportCommandSetName) : nullptr;
    if (set != nullptr) {
        auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set,
                                                        args_.commands->Bindings());
        if (!list) {
            return Result<void>::Failure(list.Error());
        }

        if (auto mapped = MapEditorViewportDisplayCommands(*list.Value(), display_); !mapped) {
            return mapped;
        }

        commands_ = Move(list.Value());
    }

    if (auto added = TryAddChild(host.Value()); !added) {
        return added;
    }

    host_ = Move(host.Value());
    LevelViewportTryoutBar* self = this;
    display_.SetOnChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        // 콤보 글(보기 모드)이 따라간다.
        if (self->toolBar_) {
            self->toolBar_->RequestRebuild();
        }
    }));
    return Result<void>::Success();
}

void LevelViewportTryoutBar::Open(const SharedPtr<ui::Element>& hint) noexcept {
    if (!host_) {
        return;
    }

    Close();
    display_.Reset();
    if (hint) {
        if (auto added = TryAddChild(hint); added) {
            hint_ = hint;
            // 자리가 없으면 크기 0으로 놓아 감춘다(Arrange).
            hint_->SetClipping(ui::ElementClipping::ClipToBounds);
        } else {
            Log::Warning(
                LogLevelEditor,
                "The Tryout mouse hint could not be put on the viewport tool bar ({Error})",
                ErrorCodeName(added.Error()));
        }
    }

    SetVisibility(ui::Visibility::Visible);
    (void)EnsureToolBar();
}

void LevelViewportTryoutBar::Close() noexcept {
    SetVisibility(ui::Visibility::Collapsed);
    if (hint_) {
        (void)RemoveChild(*hint_);
        hint_.Reset();
    }
}

Result<void> LevelViewportTryoutBar::FillSettings(ui::MenuBuilder& menu) noexcept {
    MenuFillContext context;
    if (auto added = context.Add(args_.menuContext); !added) {
        return added;
    }

    return args_.menus != nullptr
               ? args_.menus->Fill(ShellTryoutViewportSettingsMenuName, menu, context)
               : Result<void>::Success();
}

bool LevelViewportTryoutBar::EnsureToolBar() noexcept {
    // 툴바는 창의 Application이 다시 짓기 타이머를 쥔다. 아직 창에 붙지 않았으면 다음 배치가 한다.
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        return false;
    }

    if (toolBar_ && !toolBar_->IsBuiltFor(*app)) {
        toolBar_.Reset();
        toolBarTried_ = false;
    }

    if (toolBarTried_) {
        return false;
    }

    toolBarTried_ = true;
    BuildToolBar(*app);
    return static_cast<bool>(toolBar_);
}

void LevelViewportTryoutBar::BuildToolBar(ui::Application& app) noexcept {
    if (args_.menus == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The Tryout viewport has no menu registry; it has no tool bar");
        return;
    }

    auto toolBar = UniquePtr<ShellMenuToolBar>::TryMake(allocator_, allocator_, *args_.menus,
                                                        args_.shaper, true);
    Result<void> built = toolBar ? toolBar.Value()->AddMenuContext(context_)
                                 : Result<void>::Failure(toolBar.Error());
    if (built) {
        built = toolBar.Value()->SetStyleName(ui::ViewportToolBarStyleName);
    }

    if (built && commands_) {
        built = toolBar.Value()->AddCommands(*commands_);
    }

    if (built) {
        built = toolBar.Value()->Build(app, LevelViewportTryoutToolbarMenuName, host_);
    }

    if (!built) {
        Log::Warning(LogLevelEditor, "The Tryout viewport tool bar could not be built ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    toolBar_ = Move(toolBar.Value());
    // 새 툴바 크기는 다음 배치가 잰다.
    InvalidateLayout();
}

Vec2 LevelViewportTryoutBar::ComputeDesiredSize(float) const noexcept {
    return host_ ? host_->GetDesiredSize() : Vec2{};
}

Result<void> LevelViewportTryoutBar::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!host_) {
        return Result<void>::Success();
    }

    if (EnsureToolBar()) {
        // 측정이 끝난 뒤 붙은 툴바는 배치 전에 잰다.
        if (auto measured = host_->Prepass(MeasuredLayoutScale() * RelativeLayoutScale());
            !measured) {
            return measured;
        }
    }

    if (auto arranged = host_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
        !arranged) {
        return arranged;
    }

    if (!hint_ || hint_->GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 툴바의 콤보는 오른쪽에 붙는다. 남은 왼쪽 자리에 들어가지 않는 안내는 그리지 않는다(크기 0).
    const Vec2 size = hint_->GetDesiredSize();
    const float left = TryoutBarHintMargin;
    const bool fits =
        left + size.x + TryoutBarHintMargin + host_->GetDesiredSize().x <= geometry.size.x;
    return hint_->ArrangeIfNeeded(geometry.MakeChild(
        fits ? size : Vec2{}, {1, 0, 0, 1, left, (geometry.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace rocks::editor
