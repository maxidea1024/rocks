#pragma once

#include "../Private/AssistantActions.h"
#include "../Private/AssistantBlock.h"
#include "../Private/AssistantParts.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::assistant_test {

// 한 글자의 폭이 5, 한 줄의 높이가 10이다. 어디서나 줄을 바꾼다.
class LetterShaper final : public ui::TextShaper {
public:
    explicit LetterShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float) noexcept override {
        TextPersistentView view;
        auto form = text.TryGetPersistentForm(view);
        return form ? Letters(label, view.source) : Move(form);
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle&) noexcept override {
        return Letters(label, resolved);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun>,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return Letters(label, plain);
    }

private:
    Result<void> Letters(ui::TextLabel& label, StringView text) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize end = 1; end <= text.ByteCount(); ++end) {
            // UTF-8의 이어지는 byte는 앞 글자의 것이다.
            if (end < text.ByteCount() && (text.Data()[end] & 0xC0) == 0x80) {
                continue;
            }

            if (auto added =
                    clusters.TryPushBack({.byteEnd = end, .advance = 5, .breakAfter = true});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(text, clusters.View(), {}, 10.0f, false, {}, 8.0f);
    }

    Allocator& allocator_;
};

// 접히지 않은 요소 가운데 이 글이 있는지다.
inline bool ShowsText(const ui::Element& root, StringView text) noexcept {
    if (root.GetVisibility() == ui::Visibility::Collapsed) {
        return false;
    }

    if (const auto* const label = ui::ElementCast<ui::TextLabel>(&root);
        label != nullptr && label->GetText() == text) {
        return true;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (ShowsText(*root.ChildAt(index), text)) {
            return true;
        }
    }

    return false;
}

// 창 대신 요소의 단추를 받는다. 시험이 쓰는 것만 한다.
class FakeActions : public editor::AssistantActions {
public:
    const editor::AgentChat* ShownChat() const noexcept override {
        return chat;
    }

    void FocusInput() noexcept override {
        ++inputFocuses;
    }

    void SetFold(uint64, editor::AgentChatFold fold) noexcept override {
        rowFold = fold;
    }

    void SetCardFold(uint64, editor::AgentChatFold fold) noexcept override {
        cardFold = fold;
    }

    void Answer(uint64, usize answer, StringView note) noexcept override {
        ++answers;
        lastAnswer = answer;
        hadNote = !note.IsEmpty();
    }

    void SetQuestionAnswer(uint64, usize, StringView) noexcept override {
    }

    void Copy(StringView) noexcept override {
    }

    void CopyAnswer(uint64) noexcept override {
    }

    void EditMessage(uint64) noexcept override {
    }

    void Retry(uint64, bool) noexcept override {
    }

    bool HasMessage(uint64) const noexcept override {
        return true;
    }

    bool MaySend() const noexcept override {
        return maySend;
    }

    bool HasUndoableChanges(uint64) const noexcept override {
        return false;
    }

    void KeepWaiting() noexcept override {
    }

    void StopWork() noexcept override {
    }

    editor::AgentReversalBlock JudgeChanges(uint64, editor::AgentChangeSummary&) noexcept override {
        return {};
    }

    void UndoChanges(uint64, Span<const editor::AgentChangeKey>) noexcept override {
    }

    void RedoChanges(uint64) noexcept override {
    }

    uint64 ChangesStamp() const noexcept override {
        return 0;
    }

    editor::AgentFileState FileState(uint64, usize) const noexcept override {
        return {};
    }

    void RevertFile(uint64, usize, bool) noexcept override {
    }

    void UndoAll(uint64) noexcept override {
    }

    void ShowObject(uint32) noexcept override {
    }

    void OpenFile(StringView) noexcept override {
    }

    void OpenLink(StringView) noexcept override {
    }

    bool LinkExists(StringView) const noexcept override {
        return true;
    }

    uint64 LinksStamp() const noexcept override {
        return 0;
    }

    void SelectLinks(Span<const StringView>) noexcept override {
    }

    void RefreshSoon() noexcept override {
    }

    void Reconnect() noexcept override {
        ++reconnects;
    }

    editor::AgentChatEditorLink EditorLink() const noexcept override {
        return link;
    }

    StringView ProjectFolder() const noexcept override {
        return "C:/Game";
    }

    void OpenLog() noexcept override {
    }

    void OpenSettings() noexcept override {
    }

    void WriteSignIn(StringBuilderBase&) const noexcept override {
    }

    const editor::AgentChat* chat = nullptr;
    editor::AgentChatFold rowFold = editor::AgentChatFold::Auto;
    editor::AgentChatFold cardFold = editor::AgentChatFold::Auto;
    uint32 inputFocuses = 0;
    uint32 answers = 0;
    usize lastAnswer = 0;
    bool hadNote = false;
    uint32 reconnects = 0;
    editor::AgentChatEditorLink link = editor::AgentChatEditorLink::None;
    bool maySend = true;
};

// 블록의 요소를 만드는 데 필요한 것들이다. 렌더러는 그리지 않는다.
struct BlockScene {
    // 할당에 실패하면 nullptr이고, 글을 만드는 시험이 실패한다.
    static SharedPtr<ui::TextShaper> MakeShaper(Allocator& allocator) noexcept {
        auto made = SharedPtr<LetterShaper>::TryMake(allocator, allocator);
        return made ? SharedPtr<ui::TextShaper>(Move(made.Value())) : SharedPtr<ui::TextShaper>();
    }

    SystemAllocator allocator;
    FakeActions actions;
    ui::NullUiRenderer renderer{allocator};
    editor::AssistantParts parts{allocator, MakeShaper(allocator), ui::Platform{}, &renderer};
    editor::AssistantView view{parts, actions, "Claude Code"};
};

} // namespace rocks::assistant_test
