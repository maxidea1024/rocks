#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ExternalCurveCell.h"

#include "EditorCurvesLog.h"
#include "ExternalCurve.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Shell/NewAssetDialogs.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <Inspector/InspectorValueIconButton.h>
#include <Localization/Loc.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ConvertText =
    Loc("CurveCell.ConvertToInternal", "Convert to Internal Curve",
        {.note = "Button of the External Curve row. Copies the asset into the property."});
constexpr TextLiteral CreateText = Loc("CurveCell.CreateExternal", "Create External Curve");
constexpr TextLiteral CreateToolTipText =
    Loc("CurveCell.CreateExternalToolTip", "Create a new curve asset from this curve");
constexpr TextLiteral PathTitleText =
    Loc("CurveCell.PathTitle", "Choose Location for External Curve Asset");
constexpr TextLiteral AskFailedText =
    Loc("CurveCell.AskFailed", "The location of the curve asset could not be chosen ({Error}).");
constexpr TextLiteral PathTakenText =
    Loc("CurveCell.PathTaken", "The path ''{Path}'' is already in use.");
constexpr TextLiteral CreateFailedText =
    Loc("CurveCell.CreateFailed",
        "The curve asset ''{Path}'' could not be created ({Error}, {Diagnostic}).");
constexpr TextLiteral AssignFailedText =
    Loc("CurveCell.AssignFailed",
        "The curve asset ''{Path}'' was created, but this property does not use it ({Error}).");

constexpr StringView NewCurveSuffix = "_ExternalCurve";
// 에셋 칸과 단추 사이다(UE Padding(1, 0)).
constexpr float ConvertGap = 1.0f;

Text ErrorText(ErrorCode error) noexcept {
    return Text::FromValue(ErrorCodeName(error));
}

} // namespace

ExternalCurveCell::ExternalCurveCell(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator) {
}

Result<void> ExternalCurveCell::Initialize(const InspectorValueArgs& args,
                                           SharedPtr<NewAssetDialogs> dialogs) noexcept {
    if (create_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    dialogs_ = Move(dialogs);
    if (auto built = Build(args); !built) {
        return built;
    }

    handle_ = args.handle;
    editable_ = args.item.enabled && !args.item.readOnly;
    UpdateButtons();
    return Result<void>::Success();
}

Result<void> ExternalCurveCell::Build(const InspectorValueArgs& args) noexcept {
    auto inner = MakeTypeCell(args);
    if (!inner) {
        return Result<void>::Failure(inner.Error());
    }

    // 단추는 이 칸의 자식이라 콜백보다 오래 산다.
    auto convert =
        MakeValueIconButton(allocator_, args.ui.shaper, ui::icons::CloseSmall, Text(ConvertText),
                            Delegate<void()>::CreateLambda([this]() noexcept { Convert(); }));
    auto create = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, args.ui.shaper, Text(CreateText), args.ui.fontSize);
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!convert) {
        return Result<void>::Failure(convert.Error());
    }

    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    if (!create || !line) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = create.Value()->Construct(
        {.content = label.Value(),
         .horizontalAlignment = ui::StackAlignment::Center,
         .verticalAlignment = ui::StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { AskPath(); })});
    if (built) {
        built = ui::SetTextToolTip(*create.Value(), allocator_, args.ui.shaper,
                                   Text(CreateToolTipText));
    }

    if (built) {
        built = line.Value()->TryAddSlot(inner.Value().element, {.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = line.Value()->TryAddSlot(
            convert.Value(), {.before = ConvertGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = TryAddSlot(line.Value(), {});
    }

    if (built) {
        built = TryAddSlot(create.Value(), {.alignment = ui::StackAlignment::Start});
    }

    if (!built) {
        return built;
    }

    inner_ = Move(inner.Value());
    convert_ = Move(convert.Value());
    create_ = Move(create.Value());
    return Result<void>::Success();
}

Result<void> ExternalCurveCell::Show(const InspectorValueArgs& args) noexcept {
    if (!create_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    handle_ = args.handle;
    editable_ = args.item.enabled && !args.item.readOnly;
    UpdateButtons();
    return inner_.sync.IsBound() ? inner_.sync.Execute(*inner_.element, args)
                                 : Result<void>::Success();
}

void ExternalCurveCell::SetDialogs(SharedPtr<NewAssetDialogs> dialogs) noexcept {
    dialogs_ = Move(dialogs);
    UpdateButtons();
}

void ExternalCurveCell::UpdateButtons() noexcept {
    const bool single = handle_.TargetCount() == 1;
    const bool editable = single && editable_;
    const auto reference = handle_.ReadReference();
    const bool internal =
        reference && reference.Value().object.IsNull() && !reference.Value().isMissing;
    const bool external =
        reference && FindExternalCurve(handle_, reference.Value().object) != nullptr;
    convert_->SetEnabled(editable && external);
    create_->SetEnabled(editable && internal && dialogs_ && handle_.PicksAssets());
    create_->SetVisibility(single ? ui::Visibility::Visible : ui::Visibility::Collapsed);
}

void ExternalCurveCell::Convert() noexcept {
    String title(allocator_);
    if (auto resolved = ResolveDisplayText(Text(ConvertText), title); !resolved) {
        // 이름 없이도 편집은 기록한다("Edit {이름}").
        title.Clear();
    }

    if (auto converted = ConvertToInternalCurve(handle_.Parent(), title.View()); !converted) {
        Log::Warning(LogEditorCurves, "The external curve could not be copied inside ({Error})",
                     ErrorCodeName(converted.Error()));
    }
}

void ExternalCurveCell::AskPath() noexcept {
    String folder(allocator_);
    String name(allocator_);
    auto asked = dialogs_ ? handle_.SuggestAssetPath(NewCurveSuffix, folder, name)
                          : Result<void>::Failure(ErrorCode::NotReady);
    if (asked) {
        // 답하기 전에 Inspector가 행을 다시 지으면 칸이 사라진다.
        const WeakPtr<ExternalCurveCell> weak = WeakFromThis();
        asked = dialogs_->AskPath(
            *this,
            {.title = Text(PathTitleText),
             .mode = PathPickerMode::AssetName,
             .defaultFolder = folder.View(),
             .defaultName = name.View()},
            PathDialogCallback::CreateLambda([weak](StringView path) noexcept {
                const SharedPtr<ExternalCurveCell> cell = weak.Lock();
                if (!cell) {
                    Log::Warning(LogEditorCurves,
                                 "The curve asset '{Path}' was not created because its property "
                                 "is no longer shown",
                                 path);
                    return;
                }

                cell->CreateAt(path);
            }));
    }

    if (!asked) {
        Log::Error(LogEditorCurves, "The path of the curve asset could not be asked for ({Error})",
                   ErrorCodeName(asked.Error()));
        ShowError(Text::Format(AskFailedText, {{"Error", ErrorText(asked.Error())}}));
    }
}

void ExternalCurveCell::CreateAt(StringView path) noexcept {
    AssetOperationReport report(allocator_);
    if (auto created = CreateExternalCurve(handle_.Parent(), path, report); !created) {
        const StringView diagnostic = AssetDiagnosticName(report.diagnostic.code);
        Log::Error(LogEditorCurves,
                   "The curve asset '{Path}' could not be created ({Error}, {Diagnostic})", path,
                   ErrorCodeName(created.Error()), diagnostic);
        ShowError(
            created.Error() == ErrorCode::AlreadyExists
                ? Text::Format(PathTakenText, {{"Path", Text::FromValue(path)}})
                : Text::Format(CreateFailedText, {{"Path", Text::FromValue(path)},
                                                  {"Error", ErrorText(created.Error())},
                                                  {"Diagnostic", Text::FromValue(diagnostic)}}));
        return;
    }

    auto object = handle_.OpenAssetObject(report.id);
    auto assigned = object ? handle_.SetReference(object.Value())
                           : Result<CommandResult>::Failure(object.Error());
    if (assigned && assigned.Value().IsSuccess()) {
        return;
    }

    const ErrorCode error = !assigned ? assigned.Error() : assigned.Value().error;
    Log::Error(LogEditorCurves,
               "The curve asset '{Path}' was created but could not be assigned ({Error})", path,
               ErrorCodeName(error));
    ShowError(Text::Format(AssignFailedText,
                           {{"Path", Text::FromValue(path)}, {"Error", ErrorText(error)}}));
}

void ExternalCurveCell::ShowError(Text&& message) noexcept {
    auto shown = dialogs_ ? dialogs_->ShowError(*this, Move(message))
                          : Result<void>::Failure(ErrorCode::NotReady);
    if (!shown) {
        Log::Warning(LogEditorCurves, "The curve error could not be shown in a dialog ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
