#pragma once

#include "AssistantSaid.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Controls/SearchResultInfo.h>
#include <UiFramework/Text/Markdown/MarkdownDocument.h>

namespace rocks::ui {

class RichText;

} // namespace rocks::ui

namespace rocks::editor {

// 대화의 글에서 찾아 세고, 그 가운데 하나를 고른다. 화면에 만들지 않은 항목도 찾는다. 화면에 있는
// 것은 Paint가 칠한다. 대소문자(ASCII)를 가리지 않는다.
//
// 항목의 글은 푼 채로 적어 두므로, 답이 흘러오는 동안에는 바뀐 항목만 다시 읽는다. 찾는 글을 비우면
// 적어 둔 것을 놓는다.
//
// 사용 예:
//   finder.SetText("light");
//   finder.Update(chat.Entries(), firstShown);   // 대화가 바뀔 때마다 다시 부른다
//   finder.Paint(entry, parts);                  // 화면에 있는 항목마다
//   finder.Step(true);
class AssistantFinder final {
public:
    explicit AssistantFinder(Allocator& allocator) noexcept;
    ~AssistantFinder() noexcept;
    AssistantFinder(const AssistantFinder&) = delete;
    AssistantFinder& operator=(const AssistantFinder&) = delete;

    // 고른 것을 잊는다. 다음 Update가 다시 찾는다.
    void SetText(StringView text) noexcept;

    StringView GetText() const noexcept {
        return text_.View();
    }

    bool IsFinding() const noexcept {
        return !text_.IsEmpty();
    }

    // entries에서 다시 센다. 고른 것이 남아 있으면 그대로 두고, 없으면 from번 항목이나 그 뒤의 첫
    // 것을 고른다. 그것도 없으면 마지막 것이다. from이 없는 번호면 마지막 것이다. 새로 골랐으면
    // 참이다.
    Result<bool> Update(Span<const AgentChatEntry> entries, uint64 from) noexcept;
    // 다음 것이나 앞의 것을 고른다. 끝에서는 반대쪽 끝으로 간다. 찾은 것이 없으면 거짓이다.
    bool Step(bool forward) noexcept;
    // 고른 것이 entry번 항목에 있고 창 좌표 top보다 위면 그 아래의 첫 것으로 옮긴다. parts는 배치가
    // 끝난 그 항목의 조각이다.
    void SkipAbove(uint64 entry, Span<const AssistantSaid::Part> parts, float top) noexcept;

    // 고른 것의 순서와 찾은 수다. 찾는 글이 없으면 비어 있다.
    Optional<ui::SearchResultInfo> Result() const noexcept;
    // 고른 것이 든 항목이다. 없으면 0이다.
    uint64 CurrentEntry() const noexcept;

    // entry번 항목의 조각들에서 찾은 것을 모두 칠한다. 고른 것이 그 안이면 고른 글로 만든다.
    // 사용자가 그 뒤에 다른 글을 골랐으면 그대로 둔다. 찾는 글이 없으면 칠한 것을 지운다.
    void Paint(uint64 entry, Span<const AssistantSaid::Part> parts) noexcept;
    // 고른 것의 창 좌표 상자다. parts가 그 항목의 것이 아니거나 배치되지 않았으면 비어 있다.
    Optional<Box2<float>> CurrentBounds(uint64 entry,
                                        Span<const AssistantSaid::Part> parts) const noexcept;

private:
    struct Said {
        uint64 entry = 0;
        uint32 revision = 0;
        String text;
        uint32 count = 0;
    };

    // 고른 것이 든 항목(said_의 번호)과 그 안의 순서다.
    struct Pick {
        usize said = 0;
        uint32 ordinal = 0;
    };

    // 조각 안의 자리다. 조각이 없으면 화면에 없다.
    struct Place {
        const AssistantSaid::Part* part = nullptr;
        usize begin = 0;
        usize end = 0;
    };

    // entries의 글을 said_에 맞춘다. 바뀐 항목만 다시 읽는다.
    rocks::Result<void> Read(Span<const AgentChatEntry> entries) noexcept;
    // 앞의 count개만 남긴다.
    void Keep(usize count) noexcept;
    uint32 Count(StringView text) const noexcept;
    // from번 항목이나 그 뒤에서 찾은 첫 것이다. 없으면 마지막 것이다.
    Optional<Pick> PickFrom(Span<const AgentChatEntry> entries, uint64 from) const noexcept;
    Place Locate(uint32 ordinal, Span<const AssistantSaid::Part> parts) const noexcept;
    void Unselect() noexcept;

    Allocator& allocator_;
    ui::MarkdownDocument document_;
    String text_;
    Array<Said> said_;
    // 찾는 글이 바뀌어 모두 다시 세야 한다.
    bool recounts_ = false;
    Optional<Pick> pick_;
    // 고른 글로 만든 요소다. 다른 것을 고르면 푼다.
    WeakPtr<ui::RichText> selected_;
};

} // namespace rocks::editor
