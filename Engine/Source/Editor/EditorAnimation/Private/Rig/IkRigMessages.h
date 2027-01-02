#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <EditorFramework/MessageLog/MessageLogListSource.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;
struct IkRigBindIssue;
struct IkRigIssue;
struct RigTemplateMatch;

} // namespace rocks

namespace rocks::editor {

class IkRigSnapshot;

// 글이 가리키는 것이다. 하나만 차 있거나 모두 비어 있다.
struct IkRigMessageTarget {
    Name goal{};
    Name chain{};
    ObjectHandle solver{};

    bool operator==(const IkRigMessageTarget&) const noexcept = default;

    bool IsEmpty() const noexcept {
        return goal.IsNone() && chain.IsNone() && solver.IsNull();
    }
};

// IK Rig 창의 Output Log 탭이 보이는 목록이다(Docs/Design/IkRig 6.10절 — UE SIKRigOutputLog). 자동
// 만들기가 남긴 글이 앞이고, 지금 rig와 메시의 잘못이 뒤다. 줄을 열면 가리키는 솔버, 목표, 사슬을
// 고른다. 보이는 것이 같으면 Version을 올리지 않는다. 그래서 값을 끄는 동안에도 고른 줄이 남는다.
// UI 스레드 전용이다.
//
// 사용 예:
//   IkRigMessages messages(allocator, context.Acquire(), Move(reveal));
//   view->SetSource(&messages);
//   (void)messages.ShowIssues(issues, binding->Issues(), snapshot, names);   // rig가 바뀔 때마다
//   view->Refresh();
//   ...
//   view->SetSource(nullptr);   // view가 더 오래 살 수 있다
class IkRigMessages final : public MessageLogListing, public MessageLogListSource {
public:
    using RevealHandler = Delegate<void(const IkRigMessageTarget&)>;

    // reveal은 묶여 있어야 한다. context는 글을 푸는 언어다.
    IkRigMessages(Allocator& allocator, const TextContextSnapshot& context,
                  RevealHandler&& reveal) noexcept;

    IkRigMessages(const IkRigMessages&) = delete;
    IkRigMessages& operator=(const IkRigMessages&) = delete;

    // 언어가 바뀌었으면 모든 줄을 다시 푼다. 오류: 글을 풀지 못함(앞의 언어가 남는다).
    Result<void> SetContext(const TextContextSnapshot& context) noexcept;

    // 잘못의 줄을 모두 바꾼다. issues는 ValidateIkRig의 것, bindIssues는 메시와 연결한 결과다.
    // 메시가 없으면 bindIssues를 비운다. snapshot은 같은 rig를 읽은 것이다. 오류: 글을 풀지 못함,
    // 할당 실패(앞의 목록이 남는다).
    Result<void> ShowIssues(Span<const IkRigIssue> issues, Span<const IkRigBindIssue> bindIssues,
                            const IkRigSnapshot& snapshot, NamePool& names) noexcept;
    // 자동 만들기의 글을 모두 바꾼다: 쓴 템플릿, 템플릿과 다른 본, 길어진 사슬이다. 맞는 템플릿이
    // 없으면 글이 없다.
    Result<void> ShowTemplate(const RigTemplateMatch& match, NamePool& names) noexcept;
    // 자동 IK가 이어 둘 사슬을 찾지 못한 목표를 더한다.
    Result<void> AddGoalsWithoutChain(Span<const Name> goals, NamePool& names) noexcept;
    // 자동 만들기의 글을 지운다. 메시를 바꿨을 때 부른다.
    void ClearNotes() noexcept;

    // 잘못의 수다. 자동 만들기의 글은 세지 않는다.
    usize IssueCount() const noexcept {
        return lines_.Size() - noteCount_;
    }

    uint64 Version() const noexcept override {
        return version_;
    }

    MessageLogListing* Listing() const noexcept override {
        return self_;
    }

    usize Count() const noexcept override {
        return lines_.Size();
    }

    MessageLogMessageView At(usize index) const noexcept override;
    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override;
    bool CanOpen(usize index) const noexcept override;
    void Open(usize index) noexcept override;
    Text OpenLabel(usize index) const noexcept override;

private:
    struct Line {
        explicit Line(Allocator& allocator) noexcept : shownText(allocator), shownPlace(allocator) {
        }

        MessageLogSeverity severity = MessageLogSeverity::Warning;
        IkRigMessageTarget target{};
        Text text{};
        // 가리키는 것의 이름이다. 없으면 비어 있다.
        Text place{};
        // 지금 언어로 푼 것이다.
        String shownText;
        String shownPlace;
    };

    // line을 풀어 out에 더한다.
    Result<void> AddLine(Line&& line, Array<Line>& out) const noexcept;
    Result<void> AddIssue(const IkRigIssue& issue, const IkRigSnapshot& snapshot, NamePool& names,
                          Array<Line>& out) const noexcept;
    // nextGoal은 목표의 까닭을 찾기 시작할 목표의 번호다. 찾으면 그다음으로 옮긴다.
    Result<void> AddBindIssue(const IkRigBindIssue& issue, const IkRigSnapshot& snapshot,
                              NamePool& names, usize& nextGoal, Array<Line>& out) const noexcept;
    static Result<void> Resolve(const TextContextSnapshot& context, Line& line) noexcept;
    static bool SameLines(Span<const Line> left, Span<const Line> right) noexcept;
    // 자동 만들기의 글과 잘못의 줄을 바꾼다.
    Result<void> ReplaceNotes(Array<Line>&& notes) noexcept;
    Result<void> ReplaceIssues(Array<Line>&& issues) noexcept;

    Allocator& allocator_;
    // Listing이 const라서 따로 둔다.
    MessageLogListing* self_ = this;
    TextContextSnapshot context_;
    RevealHandler reveal_;
    // 앞의 noteCount_개가 자동 만들기의 글이다.
    Array<Line> lines_;
    usize noteCount_ = 0;
    uint64 version_ = 1;
};

} // namespace rocks::editor
