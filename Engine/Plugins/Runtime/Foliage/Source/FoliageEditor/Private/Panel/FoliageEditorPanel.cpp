#include "FoliageEditorPanel.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Mode/FoliageEditorMode.h"
#include "FoliagePanelLink.h"
#include "FoliagePanelText.h"
#include "FoliageToolOptions.h"
#include "FoliageToolRow.h"
#include "FoliageTypesArea.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Localization/Text.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr float FoliagePanelGap = 4.0f;
constexpr ui::StackSlot FoliagePaddedSlot{.before = FoliagePanelGap,
                                          .after = FoliagePanelGap,
                                          .crossBefore = FoliagePanelGap,
                                          .crossAfter = FoliagePanelGap};

} // namespace

FoliageEditorPanel::FoliageEditorPanel(Allocator& allocator,
                                       SharedPtr<ui::TextShaper> shaper) noexcept
    : ui::Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

FoliageEditorPanel::~FoliageEditorPanel() noexcept {
    Release();
}

Result<void> FoliageEditorPanel::Initialize(const Args& args) noexcept {
    if (args.mode == nullptr || args.modes == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto built = BuildParts(*args.mode);
    if (built) {
        built = BuildTypes(args.services, args.details);
    }

    if (built) {
        built = BuildStack();
    }

    if (built) {
        built = args.modes->AddListener(*this);
    }

    if (!built) {
        Release();
        return built;
    }

    modes_ = args.modes;
    Refresh();
    return built;
}

Result<void> FoliageEditorPanel::BuildParts(FoliageEditorMode& mode) noexcept {
    auto link = SharedPtr<FoliagePanelLink>::TryMake(allocator_);
    if (!link) {
        return Result<void>::Failure(link.Error());
    }

    link_ = Move(link.Value());
    link_->mode = &mode;
    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator_, allocator_, shaper_);
    auto tools = MakeFoliageToolRow(allocator_, shaper_, link_);
    auto toolName = ui::MakePlainLabel(allocator_, shaper_, LookOf(mode.Session().Tool()).name,
                                       ui::NormalFontSize);
    auto options = SharedPtr<FoliageToolOptions>::TryMake(allocator_, allocator_, shaper_, link_);
    if (!notice || !tools || !toolName || !options) {
        return Result<void>::Failure(!notice     ? notice.Error()
                                     : !tools    ? tools.Error()
                                     : !toolName ? toolName.Error()
                                                 : options.Error());
    }

    notice_ = Move(notice.Value());
    tools_ = Move(tools.Value());
    toolName_ = Move(toolName.Value());
    options_ = Move(options.Value());
    auto built = notice_->Initialize({.kind = ui::NoticeKind::Info});
    return built ? options_->Initialize() : Move(built);
}

Result<void> FoliageEditorPanel::BuildTypes(FoliagePaletteServices services,
                                            const FoliageDetailsServices& details) noexcept {
    services.shaper = shaper_;
    auto types =
        SharedPtr<FoliageTypesArea>::TryMake(allocator_, allocator_, services, details, link_);
    if (!types) {
        return Result<void>::Failure(types.Error());
    }

    types_ = Move(types.Value());
    return types_->Initialize();
}

Result<void> FoliageEditorPanel::BuildStack() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto built = stack.Value()->TryAddSlot(notice_, FoliagePaddedSlot);
    if (built) {
        built = stack.Value()->TryAddSlot(tools_, {});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(toolName_, FoliagePaddedSlot);
    }

    if (built) {
        built = stack.Value()->TryAddSlot(options_, {});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(
            types_, {.rule = ui::StackSizeRule::Fill, .minSize = FoliageTypesArea::MinHeight});
    }

    if (built) {
        built = TryAddChild(stack.Value());
    }

    if (built) {
        stack_ = Move(stack.Value());
    }

    return built;
}

void FoliageEditorPanel::Release() noexcept {
    frameTimer_.Reset();
    isPending_ = false;
    if (modes_ != nullptr) {
        modes_->RemoveListener(*this);
        modes_ = nullptr;
    }

    if (types_) {
        types_->Release();
    }

    if (link_) {
        link_->mode = nullptr;
    }
}

// --- 맞추기

void FoliageEditorPanel::OnUpdateRequested(editor::EditorModeManager& modes) noexcept {
    (void)modes;
    Schedule();
}

void FoliageEditorPanel::OnActiveModeLeaving(editor::EditorModeManager& modes,
                                             editor::EditorMode* mode) noexcept {
    (void)modes;
    (void)mode;
    Release();
    SetEnabled(false);
}

void FoliageEditorPanel::Schedule() noexcept {
    isPending_ = true;
    ui::Application* const app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    const SharedPtr<ui::Application*> timerApp = frameTimerApp_.Lock();
    if ((frameTimer_ && timerApp && *timerApp == app) || app == nullptr || !self) {
        // 화면에 붙지 않았으면 붙은 뒤의 배치나 FlushPending이 맞춘다.
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { FlushPending(); }));
    if (!timer) {
        Log::Warning(LogFoliageEditor, "The foliage panel could not schedule its update: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    frameTimer_ = Move(timer.Value());
    // 실패하면 다음 Schedule이 타이머를 새로 건다.
    auto context = app->WeakContext();
    frameTimerApp_ = context ? Move(context.Value()) : WeakPtr<ui::Application*>();
}

void FoliageEditorPanel::FlushPending() noexcept {
    // 타이머 콜백 안에서 토큰을 놓아도 된다.
    frameTimer_.Reset();
    if (isPending_ && IsAttached()) {
        isPending_ = false;
        Refresh();
    }
}

void FoliageEditorPanel::Refresh() noexcept {
    const FoliageEditorMode& mode = *link_->mode;
    options_->SetEnabled(modes_->CanEdit());
    auto shown = RefreshNotice(mode);
    if (shown) {
        shown = ui::BindPlainLabel(*toolName_, shaper_, LookOf(mode.Session().Tool()).name,
                                   ui::NormalFontSize);
    }

    if (shown) {
        shown = options_->Refresh();
    }

    if (shown) {
        shown = types_->Refresh();
    }

    if (!shown) {
        Log::Warning(LogFoliageEditor, "The foliage panel could not be updated: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> FoliageEditorPanel::RefreshNotice(const FoliageEditorMode& mode) noexcept {
    const Text reason = mode.BlockText();
    const bool isBlocked = !reason.IsEmpty();
    notice_->SetVisibility(isBlocked ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    return isBlocked ? notice_->SetMessage(reason) : Result<void>::Success();
}

// --- 배치

Vec2 FoliageEditorPanel::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return stack_ ? stack_->SlotDesiredSize() : Vec2{};
}

Result<void> FoliageEditorPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (isPending_) {
        // 숨은 동안 온 알림이다. 배치 안에서는 요소를 바꾸지 않고 다음 프레임에 맞춘다.
        Schedule();
    }

    return stack_ ? stack_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
