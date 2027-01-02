#pragma once

#include "../../Details/AnimationCells.h"
#include "IkRigChainFilter.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class MenuAnchor;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigBoneSource;
class IkRigChainRow;
class IkRigEdits;
class IkRigState;

// 열 머리의 열 차례다.
inline constexpr usize IkRigChainNameColumn = 0;
inline constexpr usize IkRigChainStartColumn = 1;
inline constexpr usize IkRigChainEndColumn = 2;
inline constexpr usize IkRigChainGoalColumn = 3;
inline constexpr usize IkRigChainRemoveColumn = 4;

// IK Retargeting 탭의 리타깃 사슬 목록이다(Docs/Design/IkRig 6.10절): 열 머리, 여럿 고르기, 찾기와
// 거르기, 문맥 메뉴. 고른 사슬은 IkRigSelection과 맞춘다. UI 스레드 전용이다.
//
// 사용 예(탭의 내용):
//   auto list = SharedPtr<IkRigChainList>::TryMake(allocator, allocator);
//   (void)list.Value()->Initialize({.state = &state, .edits = &edits, .bones = bones,
//                                   .shaper = shaper, .platform = platform});
//   list.Value()->Update();   // 프레임마다, IkRigState::Update 뒤
class IkRigChainList final : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(IkRigChainList, ui::Element)

public:
    struct Args {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        SharedPtr<IkRigBoneSource> bones{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 고른 사슬의 반대쪽 사슬을 만든다. 비어 있으면 Mirror Chain이 꺼진다.
        Delegate<void(Span<const Name>)> onMirror{};
    };

    // 사슬의 본 칸이다.
    enum class BoneField : uint8 {
        Start,
        End
    };

    explicit IkRigChainList(Allocator& allocator) noexcept;
    ~IkRigChainList() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당과 글자의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 그 뒤에는 목록이 비고 아무 일도 하지 않는다.
    void Release() noexcept;
    // rig나 고른 것이 바뀌었으면 목록을 맞춘다.
    void Update() noexcept;

    // 이름, 두 본, 목표 가운데 하나에 text가 든 사슬만 보인다. 대소문자는 가리지 않고, 비면
    // 모두다. 오류: 할당 실패. 그때 찾는 글은 그대로다.
    Result<void> SetSearchText(StringView text) noexcept;
    void SetFilter(const IkRigChainFilter& filter) noexcept;
    const IkRigChainFilter& Filter() const noexcept {
        return filter_;
    }

    void RemoveSelected() noexcept;
    void SortChains() noexcept;
    void MirrorSelected() noexcept;
    bool CanSort() const noexcept;
    bool CanMirror() const noexcept;

    // ---- 행이 부른다 ----

    // 행의 칸이 기대는 것이다. Release 뒤에는 null이다.
    IkRigState* State() const noexcept {
        return args_.state;
    }

    IkRigEdits* Edits() const noexcept {
        return args_.edits;
    }

    bool CanEdit() const noexcept;
    // 키의 사슬이 스냅샷의 몇째인지다. 보이지 않으면 비어 있다. 다음 Update까지 유효하다.
    Optional<usize> ChainOf(uint64 key) const noexcept;
    // 본 칸의 경고다: 메시에 없는 본, 시작 본이 끝 본의 위에 있지 않은 두 본. 없으면 빈 Text다.
    Text BoneProblem(usize chain, BoneField field) const noexcept;

    const Args& Services() const noexcept {
        return args_;
    }

    AnimationCells& Cells() noexcept {
        return cells_;
    }

    ui::HeaderRow* Header() const noexcept;
    ui::ListView* List() const noexcept;
    // 배치된 행이다. 없으면 null이다.
    IkRigChainRow* FindRow(Name chain) const noexcept;

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

    Result<void> BuildHeader() noexcept;
    Result<void> BuildList() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    bool Matches(Name name) const noexcept;
    bool Shows(usize chain) const noexcept;
    // 보일 사슬을 다시 모으고 행을 맞춘다.
    void Sync() noexcept;
    void PushSelection() noexcept;
    void PullSelection() noexcept;
    void SelectRowAt(Vec2 window) noexcept;
    template <class Fn>
    void ForEachRow(Fn&& fn) const noexcept;

    Allocator& allocator_;
    Args args_{};
    AnimationCells cells_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> menu_;
    String searchText_;
    IkRigChainFilter filter_;
    // 보이는 사슬이다. 스냅샷의 번호이고 행의 키는 여기에 1을 더한 것이다.
    Array<uint32> shown_;
    // 마지막으로 맞춘 rig와 고른 것의 번호다.
    uint64 seenRig_ = 0;
    uint64 seenSelection_ = 0;
};

} // namespace rocks::editor
