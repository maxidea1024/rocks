#include "FoliageDetailsPane.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <Inspector/InspectorView.h>
#include <Inspector/InspectorViewState.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks {

namespace {

constexpr StringView FoliageDetailsViewId = "FoliageTypeDetails";
constexpr float DetailsNoticeGap = 4.0f;
constexpr ui::StackSlot DetailsNoticeSlot{.before = DetailsNoticeGap,
                                          .after = DetailsNoticeGap,
                                          .crossBefore = DetailsNoticeGap,
                                          .crossAfter = DetailsNoticeGap};

constexpr TextLiteral NothingChosenText =
    Loc("Foliage.Details.Nothing", "Select foliage types to view their details");
constexpr TextLiteral ReadOnlyTypesText =
    Loc("Foliage.Details.ReadOnly",
        "The selected foliage types cannot be changed because at least one of their files is "
        "read-only.");

} // namespace

FoliageDetailsPane::FoliageDetailsPane(Allocator& allocator, const FoliagePaletteServices& services,
                                       const FoliageDetailsServices& details) noexcept
    : ui::Element(allocator), allocator_(allocator), services_(services), details_(details),
      editing_(allocator), layout_(editing_) {
}

FoliageDetailsPane::~FoliageDetailsPane() noexcept {
    Release();
}

// --- 만들기

Result<void> FoliageDetailsPane::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (details_.editors == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator_, allocator_, services_.shaper);
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    notice_ = Move(notice.Value());
    auto built =
        notice_->Initialize({.kind = ui::NoticeKind::Info, .message = Text(ReadOnlyTypesText)});
    notice_->SetVisibility(ui::Visibility::Collapsed);
    built = built ? BuildInspector() : Move(built);
    built = built ? BuildStack() : Move(built);
    return built ? MapCommands() : Move(built);
}

Result<void> FoliageDetailsPane::BuildInspector() noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto view = SharedPtr<editor::InspectorView>::TryMake(allocator_, allocator_, services_.shaper,
                                                          clipboard);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    inspector_ = Move(view.Value());
    layouts_[0] = {.type = TypeIdOf<FoliageType>(),
                   .customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateRaw(
                       &layout_, &FoliageTypeDetailsLayout::Customize)};
    auto made = inspector_->Initialize(
        {.editors = details_.editors,
         .viewId = FoliageDetailsViewId,
         .state = details_.state.Get(),
         .layouts = details_.layouts,
         .notifications = details_.notifications,
         .instanceLayouts = Span<const editor::InspectorInstanceLayout>(layouts_),
         .emptyText = NothingChosenText});
    if (made) {
        inspector_->SetAssetContext(details_.assets);
    }

    return made;
}

Result<void> FoliageDetailsPane::BuildStack() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto built = stack.Value()->TryAddSlot(notice_, DetailsNoticeSlot);
    built = built ? stack.Value()->TryAddSlot(inspector_, ui::Fill(1.0f)) : Move(built);
    built = built ? TryAddChild(stack.Value()) : Move(built);
    if (built) {
        stack_ = Move(stack.Value());
    }

    return built;
}

Result<void> FoliageDetailsPane::MapCommands() noexcept {
    const editor::EditorCommands* const shell = services_.commands;
    const ui::CommandSet* const generic =
        shell != nullptr ? shell->FindSet(editor::GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        // 셸 밖이다.
        return Result<void>::Success();
    }

    auto commands =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, shell->Bindings());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    // 목록은 이 요소만 쥔다.
    const auto map = [this, &commands](const Guid& id, bool isUndo) noexcept {
        return commands.Value()->Map(
            id, {.execute = Delegate<void()>::CreateLambda(
                     [this, isUndo]() noexcept { isUndo ? editing_.Undo() : editing_.Redo(); }),
                 .canExecute = Delegate<bool()>::CreateLambda([this, isUndo]() noexcept {
                     return editing_.IsStarted() &&
                            (isUndo ? editing_.CanUndo() : editing_.CanRedo());
                 })});
    };
    auto mapped = map(editor::GenericUndoCommand, true);
    mapped = mapped ? map(editor::GenericRedoCommand, false) : Move(mapped);
    if (mapped) {
        commandList_ = Move(commands.Value());
    }

    return mapped;
}

// --- 맞추기

Result<bool> FoliageDetailsPane::EnsureStarted() noexcept {
    editor::AssetEditing* const assets =
        services_.assets != nullptr ? services_.assets->ReimportEditing() : nullptr;
    if (editing_.IsStarted() || assets == nullptr) {
        return Result<bool>::Success(editing_.IsStarted());
    }

    auto started = editing_.Start(*assets);
    return started ? Result<bool>::Success(true) : Result<bool>::Failure(started.Error());
}

Result<void> FoliageDetailsPane::Refresh(Span<const AssetId> types, bool isReapplying) noexcept {
    if (!stack_ || isReleased_) {
        return Result<void>::Success();
    }

    const auto started = EnsureStarted();
    if (!started || !started.Value()) {
        return started ? Result<void>::Success() : Result<void>::Failure(started.Error());
    }

    auto entries = editing_.Find(types);
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    const bool isShowing = editing_.IsShowing(
        static_cast<const Array<FoliageTypeEditing::Entry>&>(entries.Value()).View());
    if (isShowing && editing_.IsReadOnly() == isReadOnly_) {
        layout_.Update(isReapplying);
        return Result<void>::Success();
    }

    // 문서가 바뀌기 전에 보기가 앞의 대상(열린 끌기도)을 놓는다.
    auto shown = inspector_->SetTargets({});
    shown = shown ? editing_.Show(Move(entries.Value())) : Move(shown);
    if (!shown) {
        return shown;
    }

    layout_.Update(isReapplying);
    isReadOnly_ = editing_.IsReadOnly();
    notice_->SetVisibility(isReadOnly_ ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    return inspector_->SetTargets({.document = &editing_.Document(),
                                   .commands = isReadOnly_ ? nullptr : &editing_.Commands(),
                                   .objects = editing_.Objects()});
}

void FoliageDetailsPane::Release() noexcept {
    isReleased_ = true;
    if (!editing_.IsStarted()) {
        return;
    }

    if (inspector_ && !inspector_->SetTargets({})) {
        inspector_->ForgetDocument();
    }

    editing_.Stop();
}

// --- 배치와 입력

Vec2 FoliageDetailsPane::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return stack_ ? stack_->SlotDesiredSize() : Vec2{};
}

Result<void> FoliageDetailsPane::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return stack_ ? stack_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

ui::KeyReply FoliageDetailsPane::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (commandList_ && key.input.type == input::InputEventType::KeyDown &&
        commandList_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
