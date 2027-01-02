#pragma once

#include <Base/Types.h>
#include <Core/Containers/HashSet.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/SkeletonTreeKeys.h>
#include <SkeletonView/SkeletonTreeSource.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class HeaderRow;
class MenuAnchor;
class MenuBuilder;
class TextShaper;
class TreeView;
enum class SelectionCause : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonTreeRowView;

inline constexpr float SkeletonTreeRowHeight = 22.0f;
// 머리글 줄에서 이름의 열 번호다. 이어받는 쪽의 열이 그 뒤에 온다.
inline constexpr usize SkeletonNameColumn = 0;

// 본·가상 본·소켓의 트리와 그 머리글 줄이다(Docs/Design/AnimationGraph 23.8.2절,
// MeshEditor 17.4절). 거르기와 펼침을 갖고, 고른 것은 SkeletonTreeSource의 것을 보인다. 이대로 쓰면
// 읽고 고르는 트리이고, 메시 편집기는 이어받아 이름 바꾸기, 끌기, 열을 더한다. 소유 스레드
// 전용이다.
//
// 펼침: 처음에는 모두 펼친다. 찾는 글이 있는 동안에는 언제나 모두 펼치고, 글을 비우면 사용자가 접어
// 둔 것이 다시 접힌다.
//
// 이어받는 쪽은 자기 소멸자에서 Disconnect를 부르고 자기가 건 것을 푼다. 기반의 소멸자가 돌 때는
// 이어받은 부분이 이미 없다.
//
// 사용 예:
//   auto tree = SharedPtr<SkeletonTreeView>::TryMake(allocator, allocator);
//   auto ready = tree.Value()->Initialize(
//       {.source = source, .shaper = shaper, .platform = platform});
//   if (!ready) { return ready; }
//   tree.Value()->SetSearchText("arm");
class ROCKS_SKELETONVIEW_API SkeletonTreeView : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(SkeletonTreeView, ui::Element)

public:
    struct Args {
        SharedPtr<SkeletonTreeSource> source{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 선택 — F를 눌렀을 때 고른 것에 카메라를 맞춘다. 고른 행은 트리가 보이게 한다. 비면 F를
        // 받지 않는다.
        Delegate<void()> onFrame{};
        // 선택 — 이름 열의 머리글이다. 비면 "Name"이다.
        Text nameText{};
        // 이름 열의 폭 비율이다. 이어받는 쪽이 더하는 열과 나눈다.
        float nameWeight = 0.5f;
    };

    explicit SkeletonTreeView(Allocator& allocator) noexcept;
    ~SkeletonTreeView() noexcept override;

    // 트리를 만들고 source를 듣는다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument,
    // 할당·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // source를 그만 듣는다. 요소가 더 살아 있어도 된다. 여러 번 불러도 된다.
    virtual void Disconnect() noexcept;

    // 이름에 든 글로 거른다. 오류: 할당 실패(그대로다).
    Result<void> SetSearchText(StringView text) noexcept;
    void SetBoneFilter(SkeletonBoneFilter filter) noexcept;
    // 보기 옵션을 뒤집고 트리를 맞춘다. 실패는 source가 Warning으로 남긴다.
    void ToggleOption(SkeletonViewFlag flag) noexcept;

    StringView SearchText() const noexcept {
        return searchText_.View();
    }

    SkeletonBoneFilter BoneFilter() const noexcept {
        return boneFilter_;
    }

    // 고른 본과 가상 본의 이름을 줄마다 하나씩 클립보드에 쓴다. 실패는 Warning으로 남긴다.
    void CopyBoneNames() noexcept;
    bool CanCopyBoneNames() const noexcept;

    // Initialize 뒤에만 부른다.
    SkeletonTreeSource& Source() const noexcept {
        return *args_.source;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return args_.platform;
    }

    const SkeletonTreeFilter& Filter() const noexcept {
        return filter_;
    }

    const SkeletonTreeKeys& Keys() const noexcept {
        return keys_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    // 행이 칸의 자리를 읽는 머리글 줄이다(Initialize 전이면 null).
    ui::HeaderRow* Header() const noexcept;

    // 목록과 문맥 메뉴다(Initialize 전이면 null).
    ui::TreeView* List() const noexcept;
    ui::MenuAnchor* ContextMenu() const noexcept;

    // 항목을 보이는 행이다(화면에 없으면 null).
    SkeletonTreeRowView* FindRow(uint32 item) const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    // ---- 이어받는 쪽의 자리 ----

    // 이름 열 뒤에 열을 더한다. 기본은 더하지 않는다.
    virtual Result<void> AddColumns(ui::HeaderRow& row) noexcept;
    // 행을 만든다. 트리가 Initialize를 부른다. 기본은 SkeletonTreeRowView다.
    virtual Result<SharedPtr<SkeletonTreeRowView>> MakeRow(Allocator& allocator) noexcept;
    // 오른쪽 단추 메뉴의 항목을 더한다. 기본은 "Copy Bone Names"다.
    virtual void FillContextMenu(ui::MenuBuilder& menu) noexcept;
    // 메뉴에 보일 것이 있는지다. 거짓이면 오른쪽 단추는 고르기만 한다. 기본은 본이나 가상 본을
    // 골랐을 때다.
    virtual bool HasContextMenu() const noexcept;
    // 항목 item을 트리에서 뺄지다. 본과 소켓의 거르기에 더한다. 보이는 자손이 있으면 자리는 지킨다.
    // 답이 바뀌면 RefreshFilter를 부른다. 기본은 거짓이다.
    virtual bool IsItemHidden(uint32 item) const noexcept;
    // 항목 item이 찾는 글 text에 맞는지다. text는 비지 않고 양끝 공백이 없다. 기본은 이름에 text가
    // 들었는지다(ASCII 대소문자 무시).
    virtual bool IsItemFound(uint32 item, StringView text) const noexcept;
    // 행을 모두 다시 묶기 직전이다. 거르기는 이미 새 모델의 것이다. 행을 반납하면 초점을 잃은 칸이
    // 확정하므로 고치던 것을 여기서 버린다.
    virtual void PrepareRows() noexcept;
    // 모델이 바뀌었지만 행에 보이는 항목은 그대로다. 기본은 아무것도 하지 않는다.
    virtual void HandleProfilesChanged() noexcept;

    // ---- 이어받는 쪽이 쓰는 것 ----

    // "Selected Bone Actions" 묶음을 열고 "Copy Bone Names"를 더한다.
    void AddBoneActions(ui::MenuBuilder& menu) noexcept;

    const SharedPtr<ui::TreeView>& SharedList() const noexcept {
        return tree_;
    }

    const SharedPtr<ui::MenuAnchor>& SharedContextMenu() const noexcept {
        return contextMenu_;
    }

    bool IsSearching() const noexcept;
    // 거르기를 다시 하고 행을 맞춘다.
    void RefreshFilter() noexcept;
    // 상태의 고른 것을 트리에 보인다.
    void ShowPicked() noexcept;
    // 고른 것이 보이게 부모를 펼치고 스크롤한다.
    void RevealPicked() noexcept;
    // 항목 하나가 보이게 부모를 펼치고 스크롤한다.
    void RevealItem(uint32 item) noexcept;

private:
    // TableRowSource다. 키는 SkeletonTreeKeys의 것이다.
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

    Result<void> BuildHeader() noexcept;
    Result<void> BuildContextMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    // 열의 폭이나 보이기가 바뀌었다. 보이는 행의 칸을 맞춘다.
    void HandleColumnsChanged() noexcept;

    void HandleModelChanged() noexcept;
    // 모델과 거르기에 행을 맞춘다.
    void Sync() noexcept;
    // 거르기를 다시 한다. 할당 실패면 행이 없다.
    Result<void> Collect() noexcept;
    // 찾는 중이면 모두, 아니면 사용자가 접은 것을 뺀 모두를 펼친다.
    void ApplyExpansion() noexcept;
    void HandleExpansionChanged(uint64 key, bool expanded) noexcept;

    bool TreeShowsPicked() const noexcept;
    // 다른 곳에서 고른 것을 보이고 스크롤한다.
    void HandlePicked() noexcept;
    void OpenParents(uint32 item) noexcept;
    void ScrollTo(uint32 item) noexcept;
    void HandleTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    // 고른 것 가운데 행이 없는 것을 out에 더한다. 오류: 할당 실패.
    Result<void> AppendHiddenPicks(Array<SkeletonItemRef>& out) const noexcept;
    bool IsControlHeld() const noexcept;
    // 누른 자리의 행이 고른 것이 아니면 그것만 고른다.
    void PickRowAt(Vec2 position) noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SkeletonTreeFilter filter_;
    SkeletonTreeKeys keys_;
    // 찾지 않는 동안 사용자가 접은 항목의 키다.
    HashSet<uint64> collapsed_;
    String searchText_;
    SkeletonBoneFilter boneFilter_ = SkeletonBoneFilter::All;
    // 행을 맞춘 때의 SkeletonTreeSource::ItemsRevision이다.
    uint64 itemsRevision_ = 0;
    // 코드가 트리를 고치는 중이다(트리의 알림을 사용자의 것으로 보지 않는다).
    bool syncing_ = false;
    // 트리에서 고른 것을 상태에 넣는 중이다.
    bool picking_ = false;
};

} // namespace rocks::editor
