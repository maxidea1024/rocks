#pragma once

#include "BrowserModel.h"
#include "BrowserViewMode.h"

#include "../GalleryParts.h"

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {

class Application;
class Breadcrumb;
class HeaderRow;
class ListView;
class MenuAnchor;
class ScrollView;
class ScrollBar;
class SearchBox;
class Splitter;
class TextShaper;
class TileView;
class TreeView;
class DockManager;
class UiTimer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class BrowserAssetRow;
class BrowserAssetSource;
class BrowserFolderSource;
class BrowserDetails;
class BrowserScrollPanel;

// 목록 보기 열 머리의 열 번호다(26.12절 — Name, Type, Path).
inline constexpr usize BrowserNameColumn = 0;
inline constexpr usize BrowserTypeColumn = 1;
inline constexpr usize BrowserPathColumn = 2;

// 견본 Content Browser 본체다(Docs/Design/UiToolkit 26.12절 — UE SContentBrowser). 도구 막대
// (Add·Import·Save All·뒤로·앞으로·경로·Settings), 분할 막대 왼쪽 폴더 트리 | 오른쪽 자산
// 보기(Filters·검색, 타일 또는 목록 + 열 머리, 바닥 줄)다. F2·Delete 키와 오른쪽 버튼 문맥 메뉴를
// 받는다. 행은 이 본체로 모델·열 머리를 본다.
class BrowserView final : public Element {
    ROCKS_UI_ELEMENT(BrowserView, Element)

public:
    BrowserView(Allocator& allocator, GalleryContext& context,
                SharedPtr<TextShaper> shaper) noexcept;
    ~BrowserView() noexcept override;

    // 모델을 채우고 부품을 만든 뒤 Content 폴더로 간다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize() noexcept;

    BrowserModel& Model() noexcept;
    const SharedPtr<BrowserDetails>& Details() const noexcept;
    void SetDetailsDock(DockManager* dock) noexcept;
    TreeView* FolderTree() const noexcept;
    // 지금 보이는 자산 보기(타일이면 TileView, 목록이면 ListView)다.
    ListView* AssetView() const noexcept;
    // 지금 보기 방식(타일·목록) 자산 판이 그리는 OS 파일 드롭 표시다(Docs/Design/UiToolkit 36.10절
    // — 시험용).
    DropHintState AssetDropHint() const noexcept;
    // 폴더 행(자산 보기 폴더 카드·목록 행, 트리 폴더 행)의 OS 파일 끌기 응답이다(36.2.2·36.10절 DT3
    // — 행이 OnDragOver·OnDragLeave·OnDrop에서 부른다). id가 폴더(가상 루트 제외)이고 inside면 그
    // 폴더를 놓을 곳으로 강조하고 Accept, 아니면 그 행의 강조를 지우고 Unhandled다(자산 판이 지금
    // 폴더로 받는다). OS 파일이 아니면 Unhandled다.
    DragOverReply OsFileDragOverFolder(const DragEvent& event, uint32 id, bool tree,
                                       bool inside) noexcept;
    void OsFileDragLeaveFolder(uint32 id, bool tree) noexcept;
    // 행에 놓았다 — 위 판정이 받는 자리면 그 폴더에 파일을 더한다(처리했으면 참).
    bool OsFileDropOnFolder(const DragEvent& event, uint32 id, bool tree, bool inside) noexcept;
    // 지금 강조한 놓을 폴더 id다(없으면 BrowserNoItem).
    uint32 OsFileDropFolder() const noexcept;
    // 행 key가 놓을 폴더로 강조 중인가(tree: 폴더 트리 행인가 — 같은 폴더가 두 곳에 보인다).
    bool IsOsFileDropTarget(uint64 key, bool tree) const noexcept;
    // 놓을 폴더 강조를 바꾼다(BrowserNoItem은 해제). 바뀌었으면 참(다시 그린다).
    bool SetOsFileDropFolder(uint32 folder, bool tree = false) noexcept;
    ScrollBar* AssetScrollBar() const noexcept;
    HeaderRow* Header() const noexcept;
    Breadcrumb* Path() const noexcept;
    SearchBox* Search() const noexcept;
    MenuAnchor* AddButton() const noexcept;
    MenuAnchor* FiltersButton() const noexcept;
    MenuAnchor* SettingsButton() const noexcept;
    MenuAnchor* ContextMenu() const noexcept;
    Button* ImportButton() const noexcept;
    Button* SaveAllButton() const noexcept;
    Button* BackButton() const noexcept;
    Button* ForwardButton() const noexcept;
    StringView FooterText() const noexcept;
    uint32 CurrentFolder() const noexcept;
    BrowserViewMode ViewMode() const noexcept;
    Span<const uint32> Shown() const noexcept;
    // 지금 보이는 자산 보기에서 key의 항목이다(없으면 nullptr).
    BrowserAssetRow* AssetRowFor(uint64 key) const noexcept;

    // folder로 간다(record면 이력에 넣고 앞 이력을 자른다).
    void Navigate(uint32 folder, bool record) noexcept;
    bool Back() noexcept;
    bool Forward() noexcept;
    void SetViewMode(BrowserViewMode mode) noexcept;
    void SetFilter(usize filterIndex, bool enabled) noexcept;
    bool IsFilterEnabled(usize filterIndex) const noexcept;
    // 지금 폴더에 type 항목을 만들고 고른 뒤 이름 편집을 연다(Add 메뉴).
    void CreateItem(const BrowserAssetType& type, uint32 user) noexcept;
    void Import() noexcept;
    // OS에서 놓은 파일들을 견본 자산으로 만든다(folder가 BrowserNoItem이면 지금 폴더). 확장자로
    // 형식을 고르고(모르면 DataAsset으로 하고 경고), 이름이 겹치면 _1, _2를 붙인다. 놓을 곳이
    // 폴더가 아니거나 루트면 거짓, 하나라도 만들었으면 그것을 선택해 보이고 참이다.
    bool DropFiles(Span<const String> paths, uint32 folder = BrowserNoItem) noexcept;
    void SaveAll() noexcept;
    void DeleteSelection() noexcept;
    void BeginRename(uint32 user, bool deferred) noexcept;
    Result<void> OpenContextMenu(Vec2 local, uint64 key, uint32 user) noexcept;

    // 행이 부르는 동작이다.
    bool ValidateName(uint64 key, StringView text, Text& error) noexcept;
    void CommitRename(uint64 key, StringView text, TextCommitReason reason) noexcept;

    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<void> BuildToolbar() noexcept;
    Result<void> BuildSources() noexcept;
    Result<void> BuildAssetPanel() noexcept;
    Result<SharedPtr<Button>> MakeIconButton(VectorImageKey icon) noexcept;
    Result<SharedPtr<MenuAnchor>> MakeTextMenu(StringView label, const ButtonStyle& style) noexcept;
    Result<SharedPtr<Element>> MakeAddMenu() noexcept;
    Result<SharedPtr<Element>> MakeFiltersMenu() noexcept;
    Result<SharedPtr<Element>> MakeSettingsMenu() noexcept;
    Result<SharedPtr<Element>> MakeContextMenu() noexcept;
    void ApplySort(usize column, ColumnSortMode mode) noexcept;
    void RefreshAssets() noexcept;
    void RefreshFolders() noexcept;
    void SyncPath() noexcept;
    void RevealAsset(uint64 key) noexcept;
    void UpdateFooter() noexcept;
    void UpdateHistoryButtons() noexcept;
    void SchedulePendingRename(uint64 key, uint32 user) noexcept;
    // 미룬 일(다시 채운 뒤 보이기·이름 편집)을 다음 프레임에 돌리는 프레임 타이머를 건다.
    void ScheduleDeferred() noexcept;
    void RunDeferred() noexcept;
    // 지워진 폴더를 이력에서 빼고 이웃한 같은 폴더를 합친다(26.12절).
    void PruneHistory() noexcept;
    void CopyToClipboard(StringView text) noexcept;
    uint64 AssetKeyAt(Vec2 window) const noexcept;

    Allocator& allocator_;
    GalleryContext& context_;
    SharedPtr<TextShaper> shaper_;
    BrowserModel model_;
    SharedPtr<BrowserFolderSource> folderSource_;
    SharedPtr<BrowserAssetSource> tileSource_;
    SharedPtr<BrowserAssetSource> listSource_;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<MenuAnchor> add_;
    SharedPtr<Button> import_;
    SharedPtr<Button> saveAll_;
    SharedPtr<Button> back_;
    SharedPtr<Button> forward_;
    SharedPtr<Breadcrumb> path_;
    SharedPtr<MenuAnchor> settings_;
    SharedPtr<Splitter> splitter_;
    SharedPtr<TreeView> folders_;
    SharedPtr<MenuAnchor> filters_;
    SharedPtr<SearchBox> search_;
    SharedPtr<TileView> tiles_;
    SharedPtr<BrowserScrollPanel> tilePanel_;
    SharedPtr<BrowserScrollPanel> listPanel_;
    SharedPtr<BrowserDetails> details_;
    DockManager* detailsDock_ = nullptr;
    SharedPtr<ScrollView> listScroll_;
    SharedPtr<HeaderRow> header_;
    SharedPtr<ListView> list_;
    SharedPtr<TextLabel> footer_;
    SharedPtr<MenuAnchor> contextMenu_;
    String footerText_;
    String query_;
    Array<uint32> shown_;
    Array<uint32> history_;
    usize historyIndex_ = 0;
    uint32 current_ = BrowserNoItem;
    uint32 osFileDropFolder_ = BrowserNoItem;
    bool osFileDropTree_ = false;
    uint32 typeMask_ = 0;
    BrowserViewMode mode_ = BrowserViewMode::Tiles;
    BrowserSortColumn sortColumn_ = BrowserSortColumn::Name;
    bool sortAscending_ = true;
    bool syncingFolders_ = false;
    bool switchingView_ = false;
    uint64 menuKey_ = BrowserNoItem;
    uint32 menuUser_ = 0;
    // 미룬 일을 프레임마다 보는 타이머다(26.12절). 할 일이 없으면 놓는다.
    SharedPtr<UiTimer> deferredTimer_;
    Optional<uint64> pendingReveal_;
    Optional<uint64> pendingRename_;
    uint32 pendingRenameUser_ = 0;
    uint32 pendingRenameFrames_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::ui::gallery
