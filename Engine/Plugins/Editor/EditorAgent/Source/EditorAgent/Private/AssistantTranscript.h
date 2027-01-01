#pragma once

#include "AssistantBlock.h"
#include "AssistantFinder.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SearchResultInfo.h>
#include <UiFramework/Lists/ListPlace.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Frame;
class Overlay;

} // namespace rocks::ui

namespace rocks::editor {

class AssistantChatList;
class AssistantWorking;

// 대화의 내용이다. 항목을 블록으로 묶어 세로로 쌓는다. 화면에 보이는 블록만 요소가 있으므로 대화가
// 길어져도 느려지지 않는다. 바뀐 블록만 고친다.
//
// 맨 아래를 보고 있으면 새 글을 따라 내려간다. 위로 올렸으면 그 자리에 있고 맨 아래로 가는 단추가
// 나온다.
class AssistantTranscript final : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(AssistantTranscript, Element)

public:
    // 화면 밖으로 나간 블록을 이만큼 보관했다가 다시 쓴다. 고른 글과 가로 스크롤이 남는다.
    static constexpr usize KeptBlocks = 64;

    AssistantTranscript(Allocator& allocator, AssistantView& view) noexcept;
    ~AssistantTranscript() noexcept override;

    Result<void> Build() noexcept;
    // 다른 대화를 보이기 전에 부른다.
    void Clear() noexcept;
    // 대화가 바뀌었거나 화면만 다시 맞춰야 할 때 부른다. view.actions.ShownChat()이 chat이어야
    // 한다.
    Result<void> Refresh(const AgentChat& chat) noexcept;

    // 대화의 말에서 찾아 모두 칠하고 하나를 고른다. 고른 것이 보이지 않으면 그 자리로 간다. 빈
    // 글이면 그만둔다.
    Result<void> Find(StringView text, const AgentChat& chat) noexcept;
    void StepFind(bool forward) noexcept;

    Optional<ui::SearchResultInfo> FindResult() const noexcept {
        return finder_.Result();
    }

    // 지금 보는 자리다. 맨 아래를 따라가고 있으면 비어 있다. offset은 가려지지 않은 위 끝에서
    // 재므로 가리는 높이가 달라져도 같은 줄이다.
    Optional<ui::ListPlace> Here() const noexcept;
    // Clear 뒤 첫 Refresh가 이 자리를 보인다. 없어진 항목이면 맨 위다.
    void GoTo(const ui::ListPlace& place) noexcept;
    // 맨 아래로 가서 새 글을 따라간다.
    void Follow() noexcept;
    bool IsFollowing() const noexcept;
    // 대화의 어디도 아닌 곳에서 온 휠을 대화가 받는다.
    ui::PointerReply TakeWheel(const ui::PointerEvent& event) noexcept;
    // 다음 Refresh에서 블록이 커지거나 작아져도 보던 자리가 움직이지 않는다. 카드를 펼치거나 접을
    // 때 부른다.
    void HoldPlace() noexcept;
    void ScrollPage(bool down) noexcept;
    void ScrollToStart() noexcept;

    usize BlockCount() const noexcept {
        return plan_.Size();
    }

    // index번 블록의 요소다. 만든 적이 없거나 버렸으면 nullptr이다.
    AssistantBlock* BlockAt(usize index) const noexcept;

    AssistantChatList& List() const noexcept {
        return *list_;
    }

    // 위와 아래에서 떠 있는 것에 가려지는 높이다(1.12.3절). 맨 위와 맨 아래로 가면 글이 가려지지
    // 않고, 보던 글은 창에서 제자리에 있다. find는 그 밑에서 찾기 칸이 더 가리는 높이다. 칸은
    // 스크롤 막대를 비켜 있으므로 막대는 줄지 않는다. 배치하기 전에 부른다.
    void SetInsets(float top, float bottom, float find = 0) noexcept;
    // 떠 있는 단추를 지금 모양에 맞춘다(AssistantParts::IsGlass).
    void ApplyLook() noexcept;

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

        // 목록에서 이 블록을 가리키는 키다.
        uint64 Key() const noexcept;
    };

    // 만들어 둔 블록 요소다.
    struct Kept {
        uint64 key = 0;
        uint64 signature = 0;
        SharedPtr<AssistantBlock> element;
        // 화면에서 떨어진 순서다. 0이면 화면에 있다.
        uint64 left = 0;
    };

    Result<void> PlanBlocks(const AgentChat& chat, Array<Block>& out) const noexcept;
    // 블록 key의 번호다.
    Optional<usize> FindBlock(uint64 key) const noexcept;
    Kept* FindKept(uint64 key) noexcept;
    SharedPtr<AssistantBlock> Make(const Block& block) noexcept;
    // 블록의 요소를 지금 대화에 맞춘다. 없으면 만든다.
    Result<SharedPtr<AssistantBlock>> Prepare(const Block& block, const AgentChat& chat) noexcept;
    // 화면에서 떨어진 것이 KeptBlocks보다 많으면 오래된 것부터 버린다.
    void TrimKept() noexcept;

    // 화면에 있는 첫 블록의 항목 번호다. 없으면 0이다.
    uint64 FirstShownEntry() const noexcept;
    void Paint(const Kept& kept) noexcept;
    void PaintAll() noexcept;
    // 고른 것이 보이지 않으면 스크롤한다. 옮겼으면 참이고, 배치한 뒤 다시 부른다.
    Result<bool> RevealFound() noexcept;
    void StartReveal() noexcept;
    // Here가 준 자리를 지금 가려진 높이에 맞춰 보인다.
    void ShowPlace(ui::ListPlace place) noexcept;
    // 창 좌표 y를 보이는 영역의 위 끝에서 잰다.
    Optional<float> FromTop(float y) const noexcept;
    void ShowToEnd() noexcept;
    void PlaceToEnd() noexcept;

    // ---- TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void ReleaseRow(ui::Element& row, ui::TableItem item) noexcept override;

    AssistantView& view_;
    Array<Block> plan_;
    // PlanBlocks가 다시 쓰는 자리다.
    Array<Block> next_;
    Array<Kept> kept_;
    uint64 leaves_ = 0;
    AssistantFinder finder_;
    SharedPtr<ui::Overlay> root_;
    SharedPtr<AssistantChatList> list_;
    // 마지막 행에 있다. 일하지 않을 때는 접혀 있다.
    SharedPtr<AssistantWorking> working_;
    SharedPtr<ui::Frame> toEnd_;
    // 다음 Refresh가 보일 자리다.
    Optional<ui::ListPlace> place_;
    float insetTop_ = 0;
    float insetBottom_ = 0;
    bool holds_ = false;
    bool reveals_ = false;
};

} // namespace rocks::editor
