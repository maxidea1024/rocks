#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCodeTab.h"

#include "../EditorMaterialLog.h"
#include "../MaterialDiagnosis.h"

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
#include <UiFramework/Layout/VerticalStack.h>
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

    auto content = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto copy = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args.shaper);
    auto editor =
        SharedPtr<ui::CodeEditor>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    auto notice =
        ui::MakePlainLabel(allocator_, args.shaper, MaterialCodeNoticeText, ui::NormalFontSize);
    auto tokenizer = ui::MakeHlslTokenizer(allocator_);
    if (!content || !copy || !editor || !notice || !tokenizer) {
        return Result<void>::Failure(!content  ? content.Error()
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
        built = content.Value()->TryAddSlot(copy.Value(),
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
        return built;
    }

    notice.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    diagnosis_ = args.diagnosis;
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
    docks_ = {};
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

bool MaterialCodeTab::NeedsFrames(bool isShown) const noexcept {
    return isShown && diagnosis_ != nullptr && diagnosis_->CodeRevision() != shownRevision_;
}

void MaterialCodeTab::Update(bool isShown) noexcept {
    if (NeedsFrames(isShown)) {
        Refresh();
    }
}

void MaterialCodeTab::Refresh() noexcept {
    // 실패해도 다음 변경까지 되풀이하지 않는다.
    shownRevision_ = diagnosis_->CodeRevision();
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

    if (auto opened = docks->OpenTab(MaterialEditorHlslCodeTab); !opened) {
        Log::Warning(LogEditorMaterial, "The HLSL Code tab could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
        return;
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
