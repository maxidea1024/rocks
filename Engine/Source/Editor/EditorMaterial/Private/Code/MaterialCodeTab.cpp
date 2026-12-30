#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCodeTab.h"

#include "../EditorMaterialLog.h"
#include "../MaterialDiagnosis.h"
#include "../PlatformStats/MaterialPlatformCode.h"
#include "../PlatformStats/MaterialPlatforms.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/Code/CodeEditor.h>
#include <ToolElements/Code/CodeTokenizer.h>
#include <ToolElements/Code/HlslTokenizer.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialCodeCopyText = Loc("MaterialEditor.Code.Copy", "Copy");
constexpr TextLiteral MaterialCodeCopyToolTipText =
    Loc("MaterialEditor.Code.CopyToolTip", "Copies all HLSL code to the clipboard.");
constexpr TextLiteral MaterialCodeNoticeText =
    Loc("MaterialEditor.Code.Notice",
        "Shader code is not available. See the Stats tab for the errors.");
constexpr TextLiteral MaterialCodeDefaultText =
    Loc("MaterialEditor.Code.SameAsStats", "Same as Stats");
constexpr TextLiteral MaterialCodeDefaultToolTipText =
    Loc("MaterialEditor.Code.SameAsStatsToolTip",
        "Shows the code that the Stats tab checks and marks its shader errors");
constexpr TextLiteral MaterialCodeChooseToolTipText =
    Loc("MaterialEditor.Code.PlatformToolTip", "Platform and material quality of the code");
constexpr TextLiteral MaterialCodeChosenText =
    Loc("MaterialEditor.Code.Chosen", "{Platform}, {Quality}");
constexpr TextLiteral MaterialCodePlatformNoticeText =
    Loc("MaterialEditor.Code.PlatformNotice",
        "This material cannot be translated for {Chosen}. {Error}");
constexpr TextLiteral MaterialCodePlatformFailedText =
    Loc("MaterialEditor.Code.PlatformFailed",
        "The code for {Chosen} is not available. See the Output Log.");
constexpr float MaterialCodeButtonGap = 4.0f;

// 단추 줄과 안내의 여백이다(왼쪽, 위, 오른쪽, 아래).
constexpr Vec4 MaterialCodeBarPadding{8, 4, 8, 4};

ui::StackSlot MaterialCodeBarSlot(ui::StackAlignment alignment) noexcept {
    return {.before = MaterialCodeBarPadding.y,
            .after = MaterialCodeBarPadding.w,
            .crossBefore = MaterialCodeBarPadding.x,
            .crossAfter = MaterialCodeBarPadding.z,
            .alignment = alignment};
}

} // namespace

MaterialCodeTab::MaterialCodeTab(Allocator& allocator) noexcept
    : allocator_(allocator), shown_(allocator) {
}

MaterialCodeTab::~MaterialCodeTab() noexcept {
    Stop();
}

Result<void> MaterialCodeTab::Start(Args&& args) noexcept {
    if (content_ || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = args.shaper;
    auto content = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto copy = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args.shaper);
    auto editor =
        SharedPtr<ui::CodeEditor>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    auto notice =
        ui::MakePlainLabel(allocator_, args.shaper, MaterialCodeNoticeText, ui::NormalFontSize);
    auto tokenizer = ui::MakeHlslTokenizer(allocator_);
    if (!content || !bar || !copy || !editor || !notice || !tokenizer) {
        return Result<void>::Failure(!content  ? content.Error()
                                     : !bar    ? bar.Error()
                                     : !copy   ? copy.Error()
                                     : !editor ? editor.Error()
                                     : !notice ? notice.Error()
                                               : tokenizer.Error());
    }

    // 단추는 이 객체보다 오래 살 수 있어 Stop이 콜백을 뗀다.
    Result<void> built = copy.Value()->Initialize(
        {.text = Text(MaterialCodeCopyText),
         .icon = ui::icons::Copy,
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { CopyCode(); })});
    if (built) {
        built = ui::SetTextToolTip(*copy.Value(), allocator_, args.shaper,
                                   Text(MaterialCodeCopyToolTipText));
    }

    if (built) {
        built = editor.Value()->Initialize({.tokenizer = tokenizer.Value(), .readOnly = true});
    }

    if (built) {
        // 오류가 처음 생길 때 글자가 옆으로 밀리지 않게 표지 자리를 미리 둔다.
        built = editor.Value()->View().SetDiagnostics({});
    }

    if (built) {
        built = ui::EnableEllipsis(*notice.Value(), allocator_, args.shaper, ui::NormalFontSize);
    }

    if (built) {
        built = bar.Value()->TryAddSlot(copy.Value(), {.after = MaterialCodeButtonGap});
    }

    if (built && args.platformCode != nullptr) {
        built = BuildPlatformButton(args);
        if (built) {
            built = bar.Value()->TryAddSlot(choose_, {});
        }
    }

    if (built) {
        built = content.Value()->TryAddSlot(bar.Value(),
                                            MaterialCodeBarSlot(ui::StackAlignment::Start));
    }

    if (built) {
        built = content.Value()->TryAddSlot(notice.Value(),
                                            MaterialCodeBarSlot(ui::StackAlignment::Fill));
    }

    if (built) {
        built = content.Value()->TryAddSlot(editor.Value(), ui::Fill(1));
    }

    if (!built) {
        Stop();
        choose_.Reset();
        return built;
    }

    notice.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    diagnosis_ = args.diagnosis;
    platformCode_ = args.platformCode;
    platform_ = args.platform;
    content_ = Move(content.Value());
    copy_ = Move(copy.Value());
    notice_ = Move(notice.Value());
    editor_ = Move(editor.Value());
    shownRevision_ = 0;
    SetNotice(true);
    return Result<void>::Success();
}

void MaterialCodeTab::Stop() noexcept {
    diagnosis_ = nullptr;
    platformCode_ = nullptr;
    docks_ = {};
    if (choose_) {
        choose_->DisconnectMenu();
        choose_->SetEnabled(false);
    }

    if (copy_) {
        // 콜백을 비우면 메뉴 단추가 되므로 아무 일도 하지 않는 것으로 바꾼다.
        copy_->SetOnClicked(Delegate<void()>::CreateLambda([]() noexcept {}));
        copy_->SetEnabled(false);
    }
}

void MaterialCodeTab::SetDocks(const SharedPtr<ui::DockManager>& docks) noexcept {
    docks_ = WeakPtr<ui::DockManager>(docks);
}

SharedPtr<ui::Element> MaterialCodeTab::Content() const noexcept {
    return content_;
}

bool MaterialCodeTab::IsShowingNotice() const noexcept {
    return notice_ && notice_->GetVisibility() == ui::Visibility::Visible;
}

bool MaterialCodeTab::IsPlatformChosen() const noexcept {
    return platformCode_ != nullptr && platformCode_->Platform() != nullptr;
}

bool MaterialCodeTab::NeedsFrames(bool isShown) const noexcept {
    if (!isShown) {
        return false;
    }

    if (IsPlatformChosen()) {
        return !platformCode_->IsPending() && platformCode_->Revision() != shownPlatform_;
    }

    return diagnosis_ != nullptr && diagnosis_->CodeRevision() != shownRevision_;
}

void MaterialCodeTab::Update(bool isShown) noexcept {
    if (NeedsFrames(isShown)) {
        Refresh();
    }
}

Text MaterialCodeTab::ChosenLabel() const noexcept {
    return IsPlatformChosen()
               ? Text::Format(Text(MaterialCodeChosenText),
                              {{"Platform", MaterialPlatformLabel(*platformCode_->Platform())},
                               {"Quality", MaterialPlatformQualityLabel(platformCode_->Quality())}})
               : Text(MaterialCodeDefaultText);
}

void MaterialCodeTab::Choose(const MaterialPlatform* platform,
                             material::MaterialQualityLevel quality) noexcept {
    if (platformCode_ == nullptr) {
        return;
    }

    platformCode_->Choose(platform, quality);
    // 돌아온 코드를 다시 채운다. 아직 번역하지 않은 코드는 번역한 뒤 채운다.
    shownRevision_ = 0;
    shownPlatform_ = 0;
    if (auto set = choose_->SetText(ChosenLabel()); !set) {
        Log::Warning(LogEditorMaterial,
                     "The chosen platform of the shader code could not be shown ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

Result<void> MaterialCodeTab::BuildPlatformButton(const Args& args) noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args.shaper);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    // 단추는 이 객체보다 오래 살 수 있어 Stop이 메뉴를 뗀다.
    choose_ = Move(button.Value());
    if (auto built = choose_->Initialize({.text = Text(MaterialCodeDefaultText),
                                          .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                              this, &MaterialCodeTab::MakePlatformMenu),
                                          .hasDownArrow = true});
        !built) {
        return built;
    }

    return ui::SetTextToolTip(*choose_, allocator_, args.shaper,
                              Text(MaterialCodeChooseToolTipText));
}

Result<SharedPtr<ui::Element>> MaterialCodeTab::MakePlatformMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (platformCode_ == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *choose_, shaper_, *choose_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), choose_.Get());
    menu.AddEntry(Text(MaterialCodeDefaultText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       Choose(nullptr, material::MaterialQualityLevel::High);
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return !IsPlatformChosen(); }),
                   .check = ui::MenuCheckKind::Radio,
                   .toolTip = Text(MaterialCodeDefaultToolTipText)});
    // 형식은 갈래의 차례로 놓여 있다.
    const Array<MaterialPlatform>& platforms = platformCode_->Platforms().items;
    for (usize index = 0; index < platforms.Size(); ++index) {
        const MaterialPlatform* item = &platforms[index];
        if (index == 0 || platforms[index - 1].category != item->category) {
            menu.BeginSection(MaterialPlatformCategoryLabel(item->category));
        }

        menu.AddSubMenu(MaterialPlatformLabel(*item),
                        ui::MenuFill::CreateLambda([this, item](ui::MenuBuilder& child) noexcept {
                            return FillQualities(child, *item);
                        }),
                        {.isChecked = Delegate<bool()>::CreateLambda([this, item]() noexcept {
                             return platformCode_ != nullptr && platformCode_->Platform() == item;
                         }),
                         .check = ui::MenuCheckKind::Radio,
                         .toolTip = MaterialPlatformDescription(*item)});
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

Result<void> MaterialCodeTab::FillQualities(ui::MenuBuilder& menu,
                                            const MaterialPlatform& platform) noexcept {
    const MaterialPlatform* item = &platform;
    for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
        menu.AddEntry(
            MaterialPlatformQualityLabel(quality),
            {.execute = Delegate<void()>::CreateLambda(
                 [this, item, quality]() noexcept { Choose(item, quality); }),
             .isChecked = Delegate<bool()>::CreateLambda([this, item, quality]() noexcept {
                 return platformCode_ != nullptr && platformCode_->Platform() == item &&
                        platformCode_->Quality() == quality;
             }),
             .check = ui::MenuCheckKind::Radio});
    }

    return Result<void>::Success();
}

void MaterialCodeTab::RefreshPlatform() noexcept {
    shownPlatform_ = platformCode_->Revision();
    const StringView source = platformCode_->Source();
    const Span<const String> errors = platformCode_->Errors();
    if (source.IsEmpty() && !errors.IsEmpty()) {
        SetNoticeText(Text::Format(
            Text(MaterialCodePlatformNoticeText),
            {{"Chosen", ChosenLabel()}, {"Error", Text::FromValue(errors[0].View())}}));
        SetNotice(true);
        return;
    }

    // 까닭 없이 비었으면 번역하지 못한 것이고 로그가 이미 있다.
    const bool isFailed = source.IsEmpty();
    Result<void> shown = isFailed ? Result<void>::Success() : ShowSource(source);
    if (shown && !isFailed) {
        shown = editor_->View().SetDiagnostics({});
    }

    SetNotice(isFailed || !shown);
    if (isFailed || !shown) {
        SetNoticeText(
            Text::Format(Text(MaterialCodePlatformFailedText), {{"Chosen", ChosenLabel()}}));
    }

    if (!shown) {
        Log::Warning(LogEditorMaterial, "The material shader code could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void MaterialCodeTab::Refresh() noexcept {
    if (IsPlatformChosen()) {
        RefreshPlatform();
        return;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다.
    shownRevision_ = diagnosis_->CodeRevision();
    SetNoticeText(Text(MaterialCodeNoticeText));
    const StringView source = diagnosis_->ShaderSource();
    if (source.IsEmpty()) {
        // 편집기의 코드는 두었다가 오류를 고치면 보던 자리로 돌아온다.
        SetNotice(true);
        return;
    }

    Result<void> shown = ShowSource(source);
    if (shown) {
        shown = ShowErrors();
    }

    SetNotice(!shown);
    if (!shown) {
        Log::Warning(LogEditorMaterial, "The material shader code could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> MaterialCodeTab::ShowSource(StringView source) noexcept {
    if (shown_.View() == source) {
        return Result<void>::Success();
    }

    if (auto kept = shown_.TryAssign(source); !kept) {
        shown_.Clear();
        return kept;
    }

    auto set = editor_->View().SetTextInPlace(source);
    if (!set) {
        shown_.Clear();
    }

    return set;
}

Result<void> MaterialCodeTab::ShowErrors() noexcept {
    ui::CodeView& view = editor_->View();
    Array<ui::CodeDiagnostic> found(allocator_);
    for (usize index = 0; index < diagnosis_->ErrorCount(); ++index) {
        for (const MaterialCodeMark& mark : diagnosis_->CodeMarks(index)) {
            const ui::CodePosition start{.line = mark.line - 1u};
            ui::CodeDiagnostic error{.range = {start, start},
                                     .message = Text::FromValue(mark.message.View())};
            if (mark.column != 0) {
                // 칸을 알면 그 단어에만 긋는다. 단어가 아니면 줄 전체다.
                const Optional<ui::CodeRange> word =
                    view.WordAt({.line = start.line, .column = mark.column - 1u});
                if (word) {
                    error.range = *word;
                }
            }

            if (auto added = found.TryPushBack(Move(error)); !added) {
                return added;
            }
        }
    }

    return view.SetDiagnostics(found.View());
}

void MaterialCodeTab::SetNotice(bool isNotice) noexcept {
    notice_->SetVisibility(isNotice ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    editor_->SetVisibility(isNotice ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    copy_->SetEnabled(!isNotice);
}

void MaterialCodeTab::SetNoticeText(const Text& text) noexcept {
    Result<void> set = ui::BindPlainLabel(*notice_, shaper_, text, ui::NormalFontSize);
    if (set) {
        set = ui::SetTextToolTip(*notice_, allocator_, shaper_, text);
    }

    if (!set) {
        Log::Warning(LogEditorMaterial, "The shader code notice could not be shown ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void MaterialCodeTab::CopyCode() noexcept {
    if (platform_.writeClipboardText == nullptr || shown_.IsEmpty()) {
        return;
    }

    if (auto written = platform_.writeClipboardText(shown_.View()); !written) {
        Log::Warning(LogEditorMaterial, "The material shader code could not be copied ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

void MaterialCodeTab::ShowLine(uint32 line, uint64 revision) noexcept {
    const SharedPtr<ui::DockManager> docks = docks_.Lock();
    if (diagnosis_ == nullptr || !docks) {
        return;
    }

    if (auto opened = docks->InvokeTab(MaterialEditorHlslCodeTab); !opened) {
        Log::Warning(LogEditorMaterial, "The HLSL Code tab could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
        return;
    }

    // 그 줄은 진단의 코드에 있다.
    if (IsPlatformChosen()) {
        Choose(nullptr, material::MaterialQualityLevel::High);
    }

    Update(true);
    if (IsShowingNotice() || line == 0 || revision != diagnosis_->CodeRevision()) {
        return;
    }

    ui::CodeView& view = editor_->View();
    const usize last = view.Document().LineCount() - 1;
    const usize row = line - 1 < last ? line - 1 : last;
    view.Select({.anchor = {.line = row},
                 .caret = {.line = row, .column = view.Document().Line(row).ByteCount()}});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
