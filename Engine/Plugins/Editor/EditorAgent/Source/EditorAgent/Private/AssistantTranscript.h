#pragma once

#include "AgentChatPlace.h"
#include "AssistantBlock.h"
#include "AssistantFinder.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SearchResultInfo.h>

namespace rocks::ui {

class Frame;
class Overlay;
class ScrollView;

} // namespace rocks::ui

namespace rocks::editor {

class AssistantWorking;

// 대화의 내용이다. 항목을 블록으로 묶어 세로로 쌓고, 바뀐 블록만 고친다. 앞의 블록은 그대로 두므로
// 고른 글과 펼친 것이 답이 흘러오는 동안 풀리지 않는다.
//
// 맨 아래를 보고 있으면 새 글을 따라 내려간다. 위로 올렸으면 그 자리에 있고 맨 아래로 가는 단추가
// 나온다. 긴 대화는 뒤쪽만 만들고, 앞은 단추를 눌러 더 만든다.
class AssistantTranscript final : public ui::Element {
    ROCKS_UI_ELEMENT(AssistantTranscript, Element)

public:
    // 한 번에 만드는 블록의 수다.
    static constexpr usize BlockStep = 120;

    AssistantTranscript(Allocator& allocator, AssistantView& view) noexcept;
    ~AssistantTranscript() noexcept override;

    Result<void> Build() noexcept;
    // 보일 대화를 바꾼다. 다음 Refresh가 처음부터 다시 만든다.
    void Clear() noexcept;
    Result<void> Refresh(const AgentChat& chat) noexcept;
    // 대화 안에서 text를 찾아 칠하고 보던 자리에서 가까운 것으로 간다. 아직 만들지 않은 앞쪽에
    // 있으면 거기까지 만든다. 비우면 그만둔다.
    void Find(StringView text, const AgentChat& chat) noexcept;
    void StepFind(bool forward) noexcept;

    Optional<ui::SearchResultInfo> FindResult() const noexcept {
        return finder_.Result();
    }

    // 지금 보는 자리다. 맨 아래를 보고 있으면 비어 있다.
    Optional<AgentChatPlace> Here() const noexcept;
    // Clear 다음에 부른다. 다음 Refresh가 그 자리를 보인다. 없어진 자리면 맨 아래다.
    void GoTo(const AgentChatPlace& place) noexcept;

    // 맨 아래로 가서 새 글을 따라간다.
    void Follow() noexcept;

    bool IsFollowing() const noexcept {
        return follows_;
    }

    usize BlockCount() const noexcept {
        return blocks_.Size();
    }

    AssistantBlock* BlockAt(usize index) const noexcept {
        return blocks_[index].element.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    enum class Kind : uint8 {
        Bubble,
        Answer,
        Thought,
        Actions,
        Plan,
        Changes,
        Notice,
        Decision,
        TurnTools
    };

    struct Block {
        Kind kind = Kind::Bubble;
        // 첫 항목의 번호다. TurnTools면 차례의 번호다.
        uint64 first = 0;
        // 든 항목들의 수와 revision을 더한 것이다. 바뀌면 다시 그린다.
        uint64 signature = 0;
        SharedPtr<AssistantBlock> element;

        bool IsSame(const Block& other) const noexcept {
            return kind == other.kind && first == other.first;
        }
    };

    Result<void> Plan(const AgentChat& chat, Array<Block>& out) const noexcept;
    SharedPtr<AssistantBlock> Make(const Block& block) noexcept;
    void RemoveFrom(usize index) noexcept;
    void ShowEarlier() noexcept;
    void OnScrolled(float offset) noexcept;
    // 찾은 것이 보이게 스크롤한다. 배치가 자리 잡을 때까지 몇 번 맞춘다.
    void RevealFound() noexcept;
    // 보이는 영역의 위 끝이다(창 좌표).
    float ViewTop() const noexcept;
    Result<void> ScrollToFound() noexcept;
    // 요소의 위 끝을 보이는 영역에서 잰다. 아직 자리가 없으면 비어 있다.
    Optional<float> TopOf(const ui::Element& element) const noexcept;
    Result<void> ScrollToPlace() noexcept;
    void ShowToEnd() noexcept;

    AssistantView& view_;
    Array<Block> blocks_;
    // 이 번호의 항목부터 보인다. 0이면 다음 Refresh가 정한다.
    uint64 from_ = 0;
    usize limit_ = BlockStep;
    SharedPtr<ui::Overlay> root_;
    SharedPtr<ui::ScrollView> scroll_;
    SharedPtr<ui::Frame> padded_;
    SharedPtr<ui::VerticalStack> list_;
    SharedPtr<ui::Element> earlier_;
    SharedPtr<AssistantWorking> working_;
    SharedPtr<ui::Element> toEnd_;
    // 앞을 더 만든 뒤 보던 자리를 지킨다: 끝에서의 거리와 남은 배치 수다.
    float keptFromEnd_ = 0;
    float side_ = 0;
    uint32 keeps_ = 0;
    AgentChatPlace place_;
    uint32 places_ = 0;
    AssistantFinder finder_;
    uint32 reveals_ = 0;
    bool follows_ = true;
};

} // namespace rocks::editor
