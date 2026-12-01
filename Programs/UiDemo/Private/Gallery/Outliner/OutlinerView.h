#pragma once

#include "OutlinerModel.h"

#include "../GalleryParts.h"

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {

class HeaderRow;
class MenuAnchor;
class SearchBox;
class TextShaper;
class TreeView;
class UiTimer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class OutlinerRow;
class OutlinerRowSource;

// 열 머리의 열 번호다(26.11절 — 보이기 눈, Item Label, Type).
inline constexpr usize OutlinerEyeColumn = 0;
inline constexpr usize OutlinerLabelColumn = 1;
inline constexpr usize OutlinerTypeColumn = 2;

// 견본 Outliner 본체다(Docs/Design/UiToolkit 26.11절 — UE SSceneOutliner 액터 보기). 위 줄(검색
// 상자·설정 버튼), 열 머리, 트리, 바닥 줄을 세로로 두고, F2·Delete 키와 오른쪽 버튼 문맥 메뉴를
// 받는다(트리의 조상). 행은 이 본체로 모델·트리·열 머리를 본다.
//
// 사용 예:
//   auto view = SharedPtr<OutlinerView>::TryMake(allocator, allocator, context, shaper);
//   (void)view.Value()->Initialize();
class OutlinerView final : public Element {
    ROCKS_UI_ELEMENT(OutlinerView, Element)

public:
    OutlinerView(Allocator& allocator, GalleryContext& context,
                 SharedPtr<TextShaper> shaper) noexcept;
    ~OutlinerView() noexcept override;

    // 모델을 채우고 부품을 만든다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize() noexcept;

    OutlinerModel& Model() noexcept;
    TreeView* Tree() const noexcept;
    SearchBox* Search() const noexcept;
    HeaderRow* Header() const noexcept;
    MenuAnchor* SettingsButton() const noexcept;
    MenuAnchor* ContextMenu() const noexcept;
    StringView FooterText() const noexcept;
    // 지금 트리에 보이는 key의 행이다(없으면 nullptr).
    OutlinerRow* RowFor(uint64 key) const noexcept;

    // 행이 부르는 동작이다.
    void ToggleVisibility(uint64 key) noexcept;
    void ToggleExpansion(uint64 key) noexcept;
    bool ValidateName(uint64 key, StringView text, Text& error) noexcept;
    void CommitRename(uint64 key, StringView text, TextCommitReason reason) noexcept;

    // 고른 항목 하나의 이름 편집을 시작한다(F2·메뉴 Rename — 행이 아직 없으면 보이게 스크롤하고
    // 다음 배치에서 시작한다). 고른 항목이 하나가 아니거나 World면 하지 않는다.
    void BeginRename(uint32 user, bool deferred) noexcept;
    // 고른 항목(World 제외)을 지운다.
    void DeleteSelection() noexcept;
    // parent(World·폴더 — 아니면 World) 아래에 새 폴더를 만들고 이름 편집을 시작한다(문맥 메뉴는
    // 누른 항목을 준다 — UE FCreateFolder가 메뉴 대상 폴더에 만든다).
    void CreateFolder(uint64 parent, uint32 user) noexcept;
    // 문맥 메뉴를 본체 로컬 지점에 연다(오른쪽 버튼 놓기와 같다). key는 누른 항목(빈 자리면
    // OutlinerNoItem)이다.
    Result<void> OpenContextMenu(Vec2 local, uint64 key, uint32 user) noexcept;

    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<void> BuildTopBar() noexcept;
    Result<void> BuildHeader() noexcept;
    Result<void> BuildTree() noexcept;
    Result<SharedPtr<Element>> MakeContextMenu() noexcept;
    Result<SharedPtr<Element>> MakeSettingsMenu() noexcept;
    void ApplyFilter(StringView query) noexcept;
    void ApplySort(usize column, ColumnSortMode mode) noexcept;
    void SetSortByName(bool enabled) noexcept;
    void RefreshTree() noexcept;
    void RevealKey(uint64 key) noexcept;
    void UpdateFooter() noexcept;
    void SchedulePendingRename(uint64 key, uint32 user) noexcept;
    // 미룬 일(다시 채운 뒤 보이기·이름 편집)을 다음 프레임에 돌리는 프레임 타이머를 건다.
    void ScheduleDeferred() noexcept;
    void RunDeferred() noexcept;
    uint64 RowKeyAt(Vec2 window) const noexcept;

    Allocator& allocator_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    OutlinerModel model_;
    SharedPtr<OutlinerRowSource> source_;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<SearchBox> search_;
    SharedPtr<MenuAnchor> settings_;
    SharedPtr<HeaderRow> header_;
    SharedPtr<TreeView> tree_;
    SharedPtr<TextLabel> footer_;
    SharedPtr<MenuAnchor> contextMenu_;
    String footerText_;
    // 거르기 전 펼침 상태다(검색을 지우면 되돌린다).
    Array<uint64> expandedBeforeFilter_;
    uint64 menuKey_ = OutlinerNoItem;
    uint32 menuUser_ = 0;
    // 미룬 일을 프레임마다 보는 타이머다(Docs/Design/UiToolkit 26.11절 — 이름 확정 뒤 보이기는
    // 다시 채운 다음 프레임, 이름 편집은 행이 생긴 뒤). 할 일이 없으면 놓는다.
    SharedPtr<UiTimer> deferredTimer_;
    Optional<uint64> pendingReveal_;
    Optional<uint64> pendingRename_;
    uint32 pendingRenameUser_ = 0;
    uint32 pendingRenameFrames_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::ui::gallery
