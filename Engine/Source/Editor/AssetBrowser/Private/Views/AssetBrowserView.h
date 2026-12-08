#pragma once

#include "../Model/AssetBrowserModel.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/TextContext.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class Breadcrumb;
class Button;
class HeaderRow;
class ListView;
class MenuAnchor;
class ScrollView;
class SearchBox;
class Splitter;
class TextLabel;
class TextShaper;
class TileView;
class TreeView;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserAssetSource;
class AssetBrowserFolderSource;
class AssetBrowserScrollPanel;
class EditorAssetSession;
class ShellAssetEvents;

// 목록 보기 열 머리의 열 번호다(Name, Type, Path).
inline constexpr usize AssetBrowserNameColumn = 0;
inline constexpr usize AssetBrowserTypeColumn = 1;
inline constexpr usize AssetBrowserPathColumn = 2;

// Asset Browser 본체다(Docs/Design/RocksStrata 22.5절 ST8a4 — 견본 BrowserView를 옮김, UE
// SContentBrowser): 도구 막대(뒤로·앞으로·경로·Settings), 분할 막대 왼쪽 폴더 트리(가상 뿌리
// All 아래 마운트 뿌리) | 오른쪽 자산 보기(Filters·검색, 타일 또는 목록 + 열 머리, 바닥 줄)다.
// 읽기만 한다(이름 바꾸기·삭제·끌기는 ST8a5). 셸 에셋 알림을 구독해 revision이 바뀌면 모델을 다시
// 만들고 키로 상태를 되찾는다(22.5절 ST8a4 3·10).
//
// 수명: session·events·types는 이 본체보다 오래 산다(셸이 독 영역·등록부·창 집합보다 먼저 만든다
// — PanelContext). 소멸자가 구독을 푼다. UI 스레드 전용이다.
class AssetBrowserView final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetBrowserView, ui::Element)

public:
    // texts는 문구를 푸는 셸 문맥이다(사본을 쥔다 — 경로 막대처럼 글자를 받는 부품용).
    AssetBrowserView(Allocator& allocator, EditorAssetSession& session, ShellAssetEvents& events,
                     TypeRegistry* types, SharedPtr<ui::TextShaper> shaper,
                     const TextContextSnapshot& texts) noexcept;
    ~AssetBrowserView() noexcept override;

    // 부품을 만들고 알림을 구독한 뒤 첫 모델을 만들어 처음 폴더(프로젝트 /Game, 엔진 전용
    // /Engine)로 간다. 오류: 할당 실패, 빈 shaper InvalidArgument, 두 번 부르면 AlreadyExists(모델
    // 만들기 실패는 Error 로그 — 빈 보기로 남고 다음 revision에 다시 한다).
    Result<void> Initialize() noexcept;

    // 셸 self-test 검사다(22.4절 8·22.5절 ST8a4 12). 실패한 검사마다 Error 로그다. 처음 상태를
    // 적어 두고 끝에 되돌린다.
    bool SelfCheck() noexcept;

    const AssetBrowserModel& Model() const noexcept {
        return model_;
    }

    ui::TreeView* FolderTree() const noexcept;
    // 지금 보이는 자산 보기(타일이면 TileView, 목록이면 ListView)다.
    ui::ListView* AssetView() const noexcept;
    ui::HeaderRow* Header() const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 행이 임시 레이블(열 폭 재기)에 쓰는 allocator다.
    Allocator& RowAllocator() const noexcept {
        return allocator_;
    }

    // 폴더 카드 형식 글자를 지금 문맥으로 푼 것이다(열 폭 재기).
    StringView FolderTypeName() const noexcept {
        return folderTypeName_.View();
    }

    // folder의 표시 문구다(AssetBrowserNoFolder는 All, 마운트 뿌리는 Content·Engine 현지화 문구, 그
    // 밖은 폴더 이름 값 — 22.5절 ST8a4 7). 폴더 행이 묶는다.
    Text FolderText(uint32 folder) const noexcept;
    // FolderText를 지금 문맥으로 푼 글자다(경로 막대·폴더 카드·열 폭 재기 — 글자를 받는 부품).
    StringView FolderLabel(uint32 folder) const noexcept;

    // 형식 이름의 표시 문구다(풀지 못한 형식 UnknownAssetTypeName은 현지화 "Unknown", 그 밖은 형식
    // 도구 이름 값). TypeLabel은 지금 문맥으로 푼 글자다(열 폭 재기).
    Text TypeText(StringView typeName) const noexcept;
    StringView TypeLabel(StringView typeName) const noexcept;

    // 지금 폴더 번호다(가상 뿌리 All이면 AssetBrowserNoFolder).
    uint32 CurrentFolder() const noexcept;
    Span<const uint64> Shown() const noexcept {
        return shown_.View();
    }

    AssetBrowserViewMode ViewMode() const noexcept {
        return mode_;
    }

    bool ShowsEngineContent() const noexcept {
        return showEngine_;
    }

    // 폴더 트리 원본이 쓰는 자식 목록이다(key는 폴더 viewKey 또는 AssetBrowserAllViewKey — 보이는
    // 폴더만).
    uint32 FolderChildCount(uint64 key) const noexcept;
    uint64 FolderChildKey(uint64 key, uint32 index) const noexcept;

    // folder로 간다(AssetBrowserNoFolder는 All, record면 이력에 넣고 앞 이력을 자른다).
    void Navigate(uint32 folder, bool record) noexcept;
    bool Back() noexcept;
    bool Forward() noexcept;
    void SetViewMode(AssetBrowserViewMode mode) noexcept;
    // 형식 필터를 켜고 끈다(이름 집합 — OR, 22.5절 ST8a4 3).
    void SetTypeFilter(StringView typeName, bool enabled) noexcept;
    bool IsTypeFilterEnabled(StringView typeName) const noexcept;
    void SetSearch(StringView text) noexcept;
    void SetShowEngineContent(bool show) noexcept;
    void ApplySort(usize column, ui::ColumnSortMode mode) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildToolbar() noexcept;
    Result<void> BuildSources() noexcept;
    Result<void> BuildAssetPanel() noexcept;
    Result<SharedPtr<ui::Button>> MakeIconButton(ui::VectorImageKey icon) noexcept;
    Result<SharedPtr<ui::MenuAnchor>> MakeTextMenu(const Text& label) noexcept;
    Result<SharedPtr<ui::Element>> MakeFiltersMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeSettingsMenu() noexcept;
    // 모델을 다시 만들고 키로 지금 폴더·이력·선택·스크롤을 되찾는다(22.5절 ST8a4 10).
    void Rebuild() noexcept;
    // 목록을 다시 모아 보기에 채운다(keepScroll이면 맨 위 항목 키로 스크롤을 되돌린다).
    void RefreshAssets(bool keepScroll) noexcept;
    void SyncFolderTree() noexcept;
    void SyncPath() noexcept;
    void UpdateFooter() noexcept;
    void UpdateHistoryButtons() noexcept;
    // 사라졌거나 숨긴 폴더를 이력에서 빼고 이웃한 같은 폴더를 합친다(견본 PruneHistory).
    void PruneHistory() noexcept;
    // 이력 칸 키의 폴더다(All은 AssetBrowserNoFolder, 없거나 숨김이면 found 거짓).
    uint32 ResolveFolderKey(StringView key, bool& found) const noexcept;
    bool IsFolderVisible(uint32 folder) const noexcept;
    // folder의 이력·지금 폴더 키다(All은 빈 문자열).
    StringView KeyOf(uint32 folder) const noexcept;
    bool CheckTree() noexcept;
    bool CheckViewFeatures() noexcept;

    Allocator& allocator_;
    EditorAssetSession& session_;
    ShellAssetEvents& events_;
    TypeRegistry* types_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    TextContextSnapshot texts_;
    // 글자를 받는 부품(경로 막대)과 열 폭 재기에 쓰는 푼 문구다(Initialize가 texts_로 푼다).
    String allLabel_;
    String gameRootLabel_;
    String engineRootLabel_;
    String unknownTypeLabel_;
    String folderTypeName_;
    AssetBrowserModel model_;
    SharedPtr<AssetBrowserFolderSource> folderSource_;
    SharedPtr<AssetBrowserAssetSource> tileSource_;
    SharedPtr<AssetBrowserAssetSource> listSource_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::Button> back_;
    SharedPtr<ui::Button> forward_;
    SharedPtr<ui::Breadcrumb> path_;
    SharedPtr<ui::MenuAnchor> settings_;
    SharedPtr<ui::Splitter> splitter_;
    SharedPtr<ui::TreeView> folders_;
    SharedPtr<ui::MenuAnchor> filters_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::TileView> tiles_;
    SharedPtr<AssetBrowserScrollPanel> tilePanel_;
    SharedPtr<AssetBrowserScrollPanel> listPanel_;
    SharedPtr<ui::ScrollView> listScroll_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> footer_;
    // 지금 폴더 비교 키다(빈 값은 All — 22.5절 ST8a4 3).
    String currentKey_;
    Array<String> history_;
    usize historyIndex_ = 0;
    Array<uint64> shown_;
    String query_;
    // 켜진 형식 이름이다(OR).
    Array<String> typeFilter_;
    AssetBrowserViewMode mode_ = AssetBrowserViewMode::Tiles;
    AssetBrowserSortColumn sortColumn_ = AssetBrowserSortColumn::Name;
    bool sortAscending_ = true;
    bool showEngine_ = true;
    bool engineOnly_ = false;
    bool syncingFolders_ = false;
    bool switchingView_ = false;
    // 바닥 줄이 말한 수다(self-test).
    usize footerCount_ = 0;
    usize footerSelected_ = 0;
    uint64 subscription_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::editor
