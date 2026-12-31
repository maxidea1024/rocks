#pragma once

#include "AssistantBlock.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks::ui {

class EditableTextBox;
class ScrollView;

} // namespace rocks::ui

namespace rocks::editor {

// 사용자의 답을 기다리는 물음이다. 입력 칸 바로 위에 붙어 있고 초점을 빼앗지 않는다. 그래서 치던
// 글의 Enter가 명령을 허락하지 않는다.
class AssistantRequestCard final : public AssistantBlock {
    ROCKS_UI_ELEMENT(AssistantRequestCard, AssistantBlock)

public:
    AssistantRequestCard(Allocator& allocator, AssistantView& view, uint64 request) noexcept;
    ~AssistantRequestCard() noexcept override;

    uint64 Request() const noexcept {
        return request_;
    }

    Result<void> Build() noexcept override;
    Result<void> Refresh(const AgentChat& chat) noexcept override;

    // 빈 입력 칸에서 Tab을 눌렀을 때 초점을 줄 요소다. 명령에는 허락이 아니라 거절이 먼저다.
    SharedPtr<ui::Element> FirstButton() const noexcept {
        return first_;
    }

    // 뒤에 기다리는 물음의 수다. 머리의 오른쪽 끝에 보인다.
    void SetWaiting(usize count) noexcept;
    // 카드가 쓸 수 있는 높이다. 모자라면 내용이 안에서 스크롤하고 머리와 단추는 남는다.
    void SetRoom(float height) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    // 나타난 직후인지다. 다른 것을 누르려던 클릭이 새 물음에 답하지 않게 한다.
    bool IsTooSoon() const noexcept;
    void AddDetail(const AgentChatRequest& request,
                   const SharedPtr<ui::VerticalStack>& column) noexcept;
    void AddQuestions(const AgentChatRequest& request,
                      const SharedPtr<ui::VerticalStack>& column) noexcept;
    void AddAnswers(const AgentChatRequest& request,
                    const SharedPtr<ui::VerticalStack>& column) noexcept;
    void PickChoice(usize question, usize choice) noexcept;
    void WriteAnswer(usize question) noexcept;
    void Reply(usize answer) noexcept;
    void ShowReason(bool shown) noexcept;
    // 입력 칸의 Escape다. 물음을 거절하지 않고 칸에서 나온다.
    ui::KeyReply LeaveText(const ui::KeyEvent& key, bool isReason) noexcept;

    // 물음 하나에 고른 것들이다.
    struct Question {
        explicit Question(Allocator& allocator) noexcept
            : names(allocator), buttons(allocator), picked(allocator) {
        }

        Array<String> names;
        Array<SharedPtr<ui::Button>> buttons;
        Array<bool> picked;
        SharedPtr<ui::EditableTextBox> other;
        bool multiple = false;
    };

    uint64 request_;
    usize reject_ = 0;
    bool hasReject_ = false;
    bool filled_ = false;
    bool answered_ = false;
    float room_ = NumericLimits<float>::Max();
    // 마지막으로 잰 높이다. 아직 재지 않았으면 0이다.
    float measured_ = 0;
    // 처음 놓인 때다(초).
    Optional<double> shownAt_;
    usize waitingCount_ = 0;
    SharedPtr<ui::TextLabel> waiting_;
    // waiting_을 제목의 첫 줄에 맞춘 여백이다. 함께 숨는다.
    SharedPtr<ui::Frame> waitingBox_;
    // 머리와 단추 사이에서 스크롤하는 내용이다. 없으면 비어 있다.
    SharedPtr<ui::ScrollView> body_;
    String detail_;
    Array<Question> questions_;
    SharedPtr<ui::Element> first_;
    // 까닭을 적는 칸을 여닫는 단추와 그 칸이다.
    SharedPtr<ui::Button> why_;
    SharedPtr<ui::Frame> whyIcon_;
    SharedPtr<ui::Frame> reason_;
    SharedPtr<ui::EditableTextBox> reasonBox_;
};

} // namespace rocks::editor
