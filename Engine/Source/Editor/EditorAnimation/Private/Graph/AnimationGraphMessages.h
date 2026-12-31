#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/MessageLog/MessageLogListSource.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <Localization/Text.h>

namespace rocks::nodegraph {

struct GraphDiagnostic;

} // namespace rocks::nodegraph

namespace rocks::editor {

class AnimationGraphChecker;
class GraphCanvas;
class GraphViewRead;
struct GraphActiveCanvas;

// Messages 탭의 목록이다(Docs/Design/AnimationGraph 24.6절). 검사의 진단을 줄로 복사해 쥔다. 줄을
// 열면 그 노드나 그래프로 간다. 상태 글은 오류와 경고의 수이거나, 검사하지 못한 까닭이다.
//
// 사용 예:
//   AnimationGraphMessages messages(allocator, tabs.Active(), reveal);
//   view->SetSource(&messages);
//   ...
//   if (auto shown = messages.Show(checker); shown) { view->Refresh(); }   // 검사마다
//   ...
//   view->SetSource(nullptr);   // view가 더 오래 살 수 있다
//
// UI 스레드 전용이다.
class AnimationGraphMessages final : public MessageLogListing, public MessageLogListSource {
public:
    // 줄이 가리키는 그래프를 보일 캔버스를 고른다(GraphTabs::Reveal).
    using RevealHandler = Delegate<SharedPtr<GraphCanvas>(Guid graph)>;

    // 이름은 active의 캔버스로 읽는다. active는 null이 아니고 reveal은 묶여 있어야 한다.
    AnimationGraphMessages(Allocator& allocator, SharedPtr<GraphActiveCanvas> active,
                           RevealHandler&& reveal) noexcept;

    AnimationGraphMessages(const AnimationGraphMessages&) = delete;
    AnimationGraphMessages& operator=(const AnimationGraphMessages&) = delete;

    // checker의 마지막 결과를 보인다. 노드의 이름은 지금 문서에서 읽는다. 보이는 것이 같으면 고른
    // 줄이 지워지지 않게 Version을 올리지 않는다. 오류: 문서 읽기와 할당의 오류. 실패하면 앞의
    // 목록이다.
    Result<void> Show(const AnimationGraphChecker& checker) noexcept;

    // MessageLogListing과 MessageLogListSource의 Version을 함께 구현한다. 보일 listing은 늘
    // 자신이라 값 하나로 충분하다.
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
    Text StatusText() const noexcept override;
    bool ShowsEmptyText() const noexcept override {
        return problem_ == ErrorCode::None;
    }

    bool CanOpen(usize index) const noexcept override;
    void Open(usize index) noexcept override;
    Text OpenLabel(usize index) const noexcept override;

private:
    struct Line {
        explicit Line(Allocator& allocator) noexcept : text(allocator), node(allocator) {
        }

        MessageLogSeverity severity = MessageLogSeverity::Error;
        Guid graphId{};
        Guid nodeId{};
        String text;
        // 노드의 제목 첫 줄이다. 노드가 없거나 읽지 못하면 비어 있다.
        String node;
    };

    static bool SameLines(const Array<Line>& left, const Array<Line>& right) noexcept;
    Result<void> ReadLines(const AnimationGraphChecker& checker, Array<Line>& out) const noexcept;
    Result<void> ReadNodeName(const GraphViewRead& read, const nodegraph::GraphDiagnostic& item,
                              String& out) const noexcept;

    Allocator& allocator_;
    MessageLogListing* self_ = this;
    SharedPtr<GraphActiveCanvas> active_;
    RevealHandler reveal_;
    Array<Line> lines_;
    usize errors_ = 0;
    // 검사하지 못한 까닭이다. 검사했으면 None이다.
    ErrorCode problem_ = ErrorCode::None;
    uint64 version_ = 1;
};

} // namespace rocks::editor
