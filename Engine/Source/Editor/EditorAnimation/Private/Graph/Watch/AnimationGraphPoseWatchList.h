#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class HeaderRow;
class ListView;
class MenuAnchor;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphPoseWatching;
class AnimationGraphPoseWatchRow;
struct AnimationGraphPoseWatch;

inline constexpr float AnimationGraphPoseWatchRowHeight = 24.0f;

// 열 머리의 열 차례다.
inline constexpr usize AnimationGraphPoseWatchVisibleColumn = 0;
inline constexpr usize AnimationGraphPoseWatchColorColumn = 1;
inline constexpr usize AnimationGraphPoseWatchNameColumn = 2;
inline constexpr usize AnimationGraphPoseWatchGraphColumn = 3;

// Pose Watch 탭의 목록이다(Docs/Design/AnimationGraph 28.5절): 남는 지켜보기마다 한 줄이고 이름의
// 차례다. 여럿을 고를 수 있고, 새로 켠 것을 고른다. 메뉴와 키로 노드에 가고 보임을 바꾸고 지운다.
// UI 스레드 전용이다.
//
// 사용 예(탭의 내용):
//   auto list = SharedPtr<AnimationGraphPoseWatchList>::TryMake(allocator, allocator);
//   (void)list.Value()->Initialize({.watching = watching, .shaper = shaper, ...});
//   list.Value()->Sync();   // watching->Update() 뒤
class AnimationGraphPoseWatchList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(AnimationGraphPoseWatchList, ui::Element)

public:
    // 포인터가 가리키는 것은 Release까지 산다.
    struct Args {
        SharedPtr<AnimationGraphPoseWatching> watching{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 셸의 Generic 명령 셋이다. Delete 키를 준다.
        const ui::CommandSet* generic = nullptr;
        const ui::BindingManager* bindings = nullptr;
        // 그래프를 열고 노드를 보인다.
        Delegate<void(Guid graph, Guid node)> reveal{};
    };

    explicit AnimationGraphPoseWatchList(Allocator& allocator) noexcept;
    ~AnimationGraphPoseWatchList() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 키와 메뉴를 떼고 줄을 비운다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    // 지켜보기들의 지금 상태에 맞춘다.
    void Sync() noexcept;
    // 지금까지 켠 것은 다음 Sync가 고르지 않는다.
    void MarkSeen() noexcept;

    // 노드나 그래프의 이름에 text가 든 것만 보인다. 대소문자는 가리지 않고, 비면 모두다. 오류:
    // 할당 실패. 그때 찾는 글은 그대로다.
    Result<void> SetSearchText(StringView text) noexcept;
    // 이름에서 도드라지게 할 말이다. 찾지 않으면 비었다.
    Span<const String> SearchWords() const noexcept {
        return searchWords_.View();
    }

    // --- 고른 줄에 하는 것 ---

    bool HasSelection() const noexcept;
    void GoToSelected() noexcept;
    // 모두 보이면 숨기고, 하나라도 숨었으면 모두 보인다.
    void ToggleSelectedVisible() noexcept;
    void DeleteSelected() noexcept;

    // --- 행이 쓴다 ---

    AnimationGraphPoseWatching& Watching() const noexcept {
        return *args_.watching;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return args_.platform;
    }

    // 행 키의 지켜보기다. 보이지 않는 것이면 null이다. 다음 변경까지 유효하다.
    const AnimationGraphPoseWatch* WatchOf(uint64 key) const noexcept;

    ui::HeaderRow* Header() const noexcept;
    ui::ListView* List() const noexcept;
    ui::MenuAnchor* ContextMenu() const noexcept;
    // 보일 줄이 없을 때의 글이다.
    ui::TextLabel* EmptyLabel() const noexcept;
    // 배치된 행이다. 없으면 null이다.
    AnimationGraphPoseWatchRow* FindRow(Guid node) const noexcept;

    // --- ui::Element ---

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

    // --- ui::TableRowSource ---

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    // key는 지켜보기의 order다. 껐다 켜면 새 줄이다.
    struct Shown {
        uint64 key = 0;
        Guid node{};
    };

    Result<void> BuildHeader() noexcept;
    Result<void> BuildEmptyLabel() noexcept;
    Result<void> BuildContextMenu() noexcept;
    Result<void> BuildCommands() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    Result<void> ShowEmptyText(const TextLiteral& text) noexcept;
    bool Matches(StringView name) const noexcept;
    Result<void> CollectShown(Array<Shown>& out) const noexcept;
    Result<void> CollectSelected(Array<Guid>& out) const noexcept;
    // 줄이 될 수 있는 것 가운데 가장 늦게 켠 것의 order다. 찾는 글은 보지 않는다. 없으면 0이다.
    uint64 NewestOrder() const noexcept;
    // 마지막 Sync 뒤에 켠 줄을 고르고 보이게 한다.
    Result<void> SelectNew() noexcept;
    bool IsEverySelectedVisible() const noexcept;
    void GoTo(uint64 key) noexcept;
    template <class Fn>
    void ForEachRow(Fn&& fn) const noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> empty_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SharedPtr<ui::CommandList> commands_;
    // 비었거나 하나다.
    Array<String> searchWords_;
    Array<Shown> shown_;
    // 지금까지 본 가장 큰 order다.
    uint64 newest_ = 0;
    bool isReleased_ = false;
};

} // namespace rocks::editor
