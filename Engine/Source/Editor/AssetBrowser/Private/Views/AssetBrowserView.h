#pragma once

#include "../Actions/AssetBrowserActionKind.h"
#include "../AssetBrowserFavorites.h"
#include "../AssetBrowserPreferences.h"
#include "../Model/AssetBrowserModel.h"
#include "AssetBrowserFileDialogPurpose.h"
#include "AssetBrowserRowHost.h"

#include <Localization/CultureTag.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <UiCore/Element.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/ActionButtonKind.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Lists/ColumnSortMode.h>
#include <UiFramework/Menus/MenuAction.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class ActionButton;
class Breadcrumb;
class Button;
class CommandList;
class HeaderRow;
class ListView;
class MenuAnchor;
class MenuBuilder;
class OsFileDragOperation;
class ScrollView;
class SearchBox;
class SizeBox;
class Splitter;
class TextLabel;
class TextShaper;
class TileView;
class TreeView;
class UiTimer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserActions;
class AssetBrowserAssetRow;
class AssetBrowserAssetSource;
class AssetBrowserDialogPrompter;
class AssetBrowserFavoriteSource;
class AssetBrowserFolderRow;
class AssetBrowserFolderSource;
class ImportFileDialog;
class AssetBrowserScrollPanel;
class AssetBrowserSourceArea;
class AssetKindRegistry;
class AssetThumbnailService;
struct AssetPreview;
class EditorAssetSession;
class EditorCommands;
class EditorNotifications;
class MenuRegistry;
enum class AssetBrowserMenuSection : uint8;
class PanelHost;
class ShellAssetBrowsing;
class ShellContentSaving;
class ShellAssetEvents;
struct AssetBrowserActionResult;

// 목록 보기 열 머리의 열 번호다(Name, Type, Path).
inline constexpr usize AssetBrowserNameColumn = 0;
inline constexpr usize AssetBrowserTypeColumn = 1;
inline constexpr usize AssetBrowserPathColumn = 2;
// 보일 항목·이름 편집 대기 동작을 행이 생길 때까지 다시 보는 배치 수다(넘으면 버린다 — 22.5절
// ST8a5b 7).
inline constexpr uint32 AssetBrowserRevealMaxArranges = 3;

// 항목 문맥 메뉴 항목의 켜짐이다(22.5절 ST8a5b 8 — 메뉴와 self-test가 같이 본다).
// reimport·reimportWithFile은 23.5절 세부 4(고른 것이 모두 쓸 수 있는 콘텐츠의 소유 기록 에셋 —
// 하나만이면 새 파일로도). importInto는 23.5절 7(하나만 골랐고 임포트 기록이 없으며 채우는 임포터가
// 있는 에셋 — 거짓이면 메뉴에 항목이 없다).
struct AssetBrowserMenuState {
    bool rename = false;
    bool duplicate = false;
    bool remove = false;
    bool importInto = false;
    bool reimport = false;
    bool reimportWithFile = false;
};

// Asset Browser 본체다(Docs/Design/RocksStrata 22.5절 ST8a4 — 견본 BrowserView를 옮김, UE
// SContentBrowser): 도구 막대(뒤로·앞으로·경로·Settings), 분할 막대 왼쪽 폴더 트리(가상 뿌리
// All 아래 마운트 뿌리) | 오른쪽 자산 보기(Filters·검색, 타일 또는 목록 + 열 머리, 바닥 줄)다.
// 조작(이름 바꾸기·복제·삭제·되돌리기 — ST8a5b)은 AssetBrowserActions 흐름이 한다(끌기는 ST8a5c).
// 셸 에셋 알림을 구독해 revision이 바뀌면 모델을 다시 만들고 키로 상태를 되찾는다(22.5절 ST8a4
// 3·10).
//
// 수명: session·events·types는 이 본체보다 오래 산다(셸이 독 영역·등록부·창 집합보다 먼저 만든다
// — PanelContext). 소멸자가 구독을 푼다. UI 스레드 전용이다.
class AssetBrowserView final : public ui::Element,
                               public AssetBrowsingProvider,
                               public AssetBrowserRowHost {
    ROCKS_UI_ELEMENT(AssetBrowserView, ui::Element)

public:
    // 메뉴 채우기 문맥 객체 형식 마커다(MenuFillContext::Find<AssetBrowserView>).
    static constexpr StringView MenuContextName = "AssetBrowserView";

    // 경로 막대처럼 글자를 받는 부품용 문구는 이 보기가 붙은 창의 언어로 푼다(창 언어가 바뀌면
    // 다시 푼다 — Docs/Design/Localization 9.2d절 LZ2d3).
    AssetBrowserView(Allocator& allocator, EditorAssetSession& session, ShellAssetEvents& events,
                     TypeRegistry* types, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetBrowserView() noexcept override;

    // 형식 이름·아이콘·범주와 에셋 두 번 누르기가 쓰는 종류 등록부다(33장 STD146 — 셸
    // PanelContext::kinds, 이 부품보다 오래 산다). null이면 도구 이름과 일반 아이콘이고 에셋 두 번
    // 누르기가 Info만 남긴다. 다음 Rebuild부터 반영한다.
    void SetKinds(AssetKindRegistry* kinds) noexcept {
        kinds_ = kinds;
    }

    // 문맥 메뉴를 채울 메뉴 등록부다(셸 PanelContext::menus — 이 부품보다 오래 산다). null이면 문맥
    // 메뉴가 열리지 않는다(Warning).
    void SetMenus(MenuRegistry* menus) noexcept {
        menus_ = menus;
    }

    // 범위 명령 목록을 만들 셸 명령 등록부다(셸 PanelContext::commands — 이 부품보다 오래 산다,
    // Initialize 전에 준다). null이거나 Generic 셋이 없으면 Initialize가 Warning 뒤 목록 없이
    // 간다(Rename·Duplicate·Delete·Undo·Redo 키가 빠지고 메뉴 단축키 표시가 빈다 — 26장 STD88).
    void SetCommands(EditorCommands* commands) noexcept {
        shellCommands_ = commands;
    }

    // 셸 에셋 브라우저 연결에 이 보기를 건다(29장 ST6b3d 세부 5 — 셸 PanelContext::assetBrowsing,
    // 이 부품보다 오래 산다, 소멸자가 뗀다). host·panel은 이 보기를 앞에 내는 곳이다(PanelContext의
    // host·panel — 셸 Content Drawer가 만든 것이면 null·빈 값). 건 보기가 주 브라우저가 되고 사람이
    // 누를 때마다 다시 주 브라우저가 된다(20.10절 STD162). null이면 걸지 않는다. 걸기 실패는
    // Warning이다.
    void SetBrowsing(ShellAssetBrowsing* browsing, PanelHost* host, StringView panel) noexcept;
    // 폴더 Save All이 쓰는 셸 저장 서비스다(36장 36.3절 13 — null이면 Save All 항목이 없다).
    // saving은 이 보기보다 오래 산다.
    void SetSaving(ShellContentSaving* saving) noexcept {
        saving_ = saving;
    }

    // 끌어 놓기 결과·실패 알림을 띄울 셸 알림 서비스다(36장 36.3절 21 —
    // PanelContext::notifications, 이 보기보다 오래 산다). null이면 알림 대신 Info 로그다.
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // 타일이 쓰는 썸네일 서비스다(52장 — Initialize 전에 준다, null이면 종류 그림만 보인다).
    void SetThumbnails(AssetThumbnailService* thumbnails) noexcept {
        thumbnails_ = thumbnails;
    }

    // 보기 방식과 타일 크기를 저장하는 설정 문맥이다(셸 PanelContext::settings — Initialize 전에
    // 준다, 이 보기보다 오래 산다). null이면 바꾼 값이 이 보기에만 남는다.
    void SetSettings(config::ConfigContext* settings) noexcept {
        settingsContext_ = settings;
    }

    // 도구 줄 오른쪽 끝에 둘 요소다(PanelContext::barEnd — 서랍의 배치 단추). Initialize 전에
    // 부른다. null이면 두지 않는다.
    void SetBarEnd(const SharedPtr<ui::Element>& element) noexcept {
        barEnd_ = element;
    }

    // 검색 칸이다(Content Drawer가 열릴 때 초점을 준다 — Initialize 전이면 null).
    SharedPtr<ui::Element> SearchField() const noexcept;

    // 누르면 셸의 주 브라우저가 된다(아래로 흘려보낸다).
    ui::PointerReply OnPreviewPointerDown(const ui::PointerEvent& event) noexcept override;

    // AssetBrowsingProvider다(29장 ST6b3d 세부 5): 고른 에셋(폴더 빼고 보기 순서)과 에셋 보이기
    // (색인 id → 경로 → 목록 키 → Show in Folder, 목록에 없으면 모델을 다시 만든 뒤 한 번 더 —
    // 여럿은 첫 에셋 폴더의 것만 고른다, 36장 36.3절 20).
    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override;
    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override;
    // 폴더로 가서 Import 파일 대화상자를 연다(36장 36.3절 16 — Add 메뉴 Import Content).
    Result<void> ImportInto(StringView folder) noexcept override;
    // 폴더로 가서 새 에셋의 임시 항목에 이름을 짓게 한다(33.12절 10).
    Result<void> BeginCreate(AssetInlineCreateArgs&& args) noexcept override;

    // 범위 명령 목록이다(없을 수 있다 — self-test·메뉴 단축키 표시).
    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    // 문맥 메뉴 묶음 하나를 채운다(등록부 동적 묶음이 부른다 — 25장 STD82). 메뉴를 연 항목·
    // 사용자·지금 고른 것·기록을 따른다.
    void FillMenuSection(AssetBrowserMenuSection section, ui::MenuBuilder& menu) noexcept;

    // 에셋 하나를 그 타입의 여는 쪽으로 연다(두 번 누르기 — 24.5절 세부 9). 여는 쪽이 없으면 Info
    // "No editor is registered for '<타입>'"이고, 여는 쪽의 실패는 여는 쪽이 알린다(Info로 남긴다).
    void OpenAsset(uint32 item) noexcept;
    // 새 에셋(33.12절 5 — UE OnBeginCreateAsset): 지금 폴더에 type 종류의 임시 항목("New<도구
    // 이름>", 차 있으면 뒤에 번호)을 넣고 고른 뒤 이름 편집을 연다. 확정(Enter)이면 종류의 만드는
    // 함수를 부르고 만든 에셋을 고르며, Esc·초점 잃음이면 버린다. 켜짐은 New Folder와 같고(쓸 수
    // 있는 콘텐츠 아래) 이미 이름 짓는 중이면 꺼진다. 켜지지 않았거나 만드는 함수가 없으면 아무것도
    // 하지 않는다.
    bool CanCreateAssets() const noexcept;
    void BeginCreateAsset(TypeId type, uint32 user) noexcept;
    // 따로 등록한 만드는 방법(AssetKindRegistry::Creation::id — 33.12절 11)으로 만든다. 처음
    // 이름은 그 방법의 것이다. 그 밖은 위와 같다. 방법이 놓였으면 아무것도 하지 않는다.
    void BeginCreateWith(uint64 creation, uint32 user) noexcept;
    // 새 폴더(36장 STD183 — UE NewFolderItemRequested): key(폴더 viewKey — 0이면 지금 폴더) 안에
    // 임시 폴더 항목("NewFolder", 차 있으면 NewFolder1…)을 넣고 고른 뒤 이름 편집을 연다. 디스크는
    // 건드리지 않는다. inTree면 폴더 트리 행에서, 아니면 자산 보기 카드에서 편집한다(부모가 지금
    // 폴더가 아니면 트리). Enter면 그 이름으로 폴더를 만들고 고르며(트리면 그 폴더로 간다),
    // Esc·초점 잃음이면 버린다. 켜짐은 임포트와 같고(쓸 수 있는 콘텐츠 아래, CanImportInto) 이미
    // 이름 짓는 중이면 꺼진다. 켜지지 않았으면 아무것도 하지 않는다.
    bool CanCreateFolderAt(uint64 key) const noexcept;
    void CreateFolderAt(uint64 key, bool inTree, uint32 user) noexcept;

    // 부품을 만들고 알림을 구독한 뒤 첫 모델을 만들어 처음 폴더(프로젝트 /Game, 엔진 전용
    // /Engine)로 간다. 오류: 할당 실패, 빈 shaper InvalidArgument, 두 번 부르면 AlreadyExists(모델
    // 만들기 실패는 Error 로그 — 빈 보기로 남고 다음 revision에 다시 한다).
    Result<void> Initialize() noexcept;

    // 셸 self-test 검사다(22.4절 8·22.5절 ST8a4 12). 실패한 검사마다 Error 로그다. 처음 상태를
    // 적어 두고 끝에 되돌린다(Show Engine Content는 켜고 검사한 뒤 되돌린다). context의
    // scratchProject면 /Game 임포트 검사도 한다(23장 23.5절 세부 6 — 아니면 Info로 건너뜀).
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    const AssetBrowserModel& Model() const noexcept override {
        return model_;
    }

    ui::TreeView* FolderTree() const noexcept;
    // 지금 보이는 자산 보기(타일이면 TileView, 목록이면 ListView)다.
    ui::ListView* AssetView() const noexcept override;
    ui::HeaderRow* Header() const noexcept override;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept override {
        return shaper_;
    }

    // 행이 임시 레이블(열 폭 재기)에 쓰는 allocator다.
    Allocator& RowAllocator() const noexcept override {
        return allocator_;
    }

    const AssetKindRegistry* Kinds() const noexcept override {
        return kinds_;
    }

    AssetId AssetIdOf(uint64 key) const noexcept override;
    bool IsUnsaved(AssetId asset) const noexcept override;

    // 폴더 카드 형식 글자를 지금 문맥으로 푼 것이다(열 폭 재기).
    StringView FolderTypeName() const noexcept override {
        return folderTypeName_.View();
    }

    AssetThumbnailService* Thumbnails() const noexcept override {
        return thumbnails_;
    }

    // folder의 표시 문구다(AssetBrowserNoFolder는 All, `/Game`·`/Engine` 뿌리는 Content·Engine
    // 현지화 문구, 그 밖(플러그인 뿌리 포함)은 폴더 이름 값 — 22.5절 ST8a4 7). 폴더 행이 묶는다.
    Text FolderText(uint32 folder) const noexcept;
    // FolderText를 지금 문맥으로 푼 글자다(경로 막대·폴더 카드·열 폭 재기 — 글자를 받는 부품).
    StringView FolderLabel(uint32 folder) const noexcept override;

    // 형식 칸의 표시 문구다(종류 표시 이름, 종류가 없으면 도구 이름 값, 풀지 못한 형식은 현지화
    // "Unknown" — 33장 STD148). TypeLabel은 지금 문맥으로 푼 글자다(열 폭 재기).
    Text TypeText(const AssetBrowserType& type) const noexcept override;
    StringView TypeLabel(const AssetBrowserType& type) const noexcept override;

    // 지금 폴더 번호다(가상 뿌리 All이면 AssetBrowserNoFolder).
    uint32 CurrentFolder() const noexcept;
    Span<const uint64> Shown() const noexcept override {
        return shown_.View();
    }

    AssetBrowserViewMode ViewMode() const noexcept {
        return mode_;
    }

    AssetThumbnailSize ThumbnailSize() const noexcept override {
        return thumbnailSize_;
    }

    bool ShowsEngineContent() const noexcept {
        return showEngine_;
    }

    bool ShowsPluginContent() const noexcept {
        return showPlugins_;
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
    // 타일 크기를 바꾼다(52.4절 11). 맨 위에 보이던 타일이 맨 위에 남는다.
    void SetThumbnailSize(AssetThumbnailSize size) noexcept;
    // 사용자가 고른 보기 방식과 크기다: 바꾸고 사용자 설정에 저장한다.
    void ChooseViewMode(AssetBrowserViewMode mode) noexcept;
    void ChooseThumbnailSize(AssetThumbnailSize size) noexcept;
    // 형식 필터를 켜고 끈다(이름 집합 — OR, 22.5절 ST8a4 3).
    void SetTypeFilter(StringView typeName, bool enabled) noexcept;
    bool IsTypeFilterEnabled(StringView typeName) const noexcept;
    void SetSearch(StringView text) noexcept;
    // 폴더 트리를 이름으로 거른다(맞는 폴더와 조상만, 대소문자 무시). 비우면 거르기 전의 펼침으로
    // 돌아간다.
    void SetFolderSearch(StringView text) noexcept;
    // 왼쪽 소스 패널을 보이는지와, 사용자가 고른 보이기(저장한다)다.
    bool ShowsSources() const noexcept;
    void ChooseShowSources(bool show) noexcept;
    // Favorites 영역이다: 보이는 행 키, 보이기(사용자가 고른 것은 저장한다), 검색, 폴더 더하기와
    // 빼기.
    Span<const uint64> ShownFavorites() const noexcept;
    bool ShowsFavorites() const noexcept;
    void ChooseShowFavorites(bool show) noexcept;
    void SetFavoriteSearch(StringView text) noexcept;
    void SetFavoriteFolders(Span<const uint32> folders, bool isFavorite) noexcept;
    // 잠그면 Browse to Asset이 이 보기를 건너뛴다.
    void SetLocked(bool locked) noexcept;
    bool IsLocked() const noexcept override {
        return locked_;
    }
    // 엔진 소유 콘텐츠(`/Engine`·엔진 플러그인)·플러그인 콘텐츠를 보이고 숨긴다(설정 메뉴 — UE Show
    // Engine Content·Show Plugin Content, 엔진 플러그인은 둘 다 켜야 보인다). 지금 폴더가 숨으면
    // /Game으로 간다. 엔진 전용 세션이면 무시한다.
    void SetShowEngineContent(bool show) noexcept;
    void SetShowPluginContent(bool show) noexcept;
    void ApplySort(usize column, ui::ColumnSortMode mode) noexcept;

    // 조작이다(22.5절 ST8a5b — 흐름은 AssetBrowserActions). 진행 중인 동작이 있으면 무시한다.
    // BeginRename은 하나만 골랐을 때 그 행의 이름 편집을 시작한다(행이 없으면 대기 동작).
    void BeginRename(uint32 user) noexcept;
    void DuplicateSelection(uint32 user) noexcept;
    void DeleteSelection() noexcept;
    void UndoChange() noexcept;
    void RedoChange() noexcept;
    // 이름 편집 검사·확정이다(행 InlineEditableText가 부른다 — key는 그 행의 목록 부품 키).
    bool ValidateName(uint64 key, StringView name, Text& error) const noexcept override;
    void CommitRename(uint64 key, StringView name, ui::TextCommitReason reason) noexcept override;
    // 지금 고른 것에 대한 항목 문맥 메뉴 켜짐이다.
    AssetBrowserMenuState MenuState() const noexcept;

    // 임포트다(Docs/Design/RocksStrata 23.5절 세부 2–4). Import 단추·빈 자리 메뉴는 지금 폴더가
    // 쓸 수 있는 콘텐츠 아래이고 세션이 임포트할 수 있고 동작·대화상자가 쉬고 있을 때만 켜진다.
    // OpenImportDialog·ReimportSelectionWithNewFile은 파일 열기 대화상자를 시스템 모달 task로
    // 맡긴다(창 호스트가 이번 프레임 뒤에 연다 — STD59). 켜지지 않았으면 아무것도 하지 않는다.
    bool CanImportHere() const noexcept;
    void OpenImportDialog() noexcept;
    // 고른 에셋에 넣을 파일을 묻는다("Import..." — 23.5절 7).
    void ImportIntoSelection() noexcept;
    void ReimportSelection() noexcept;
    void ReimportSelectionWithNewFile() noexcept;
    // 끌어 옮기기 놓을 곳 판정이다(22.5절 ST8a5c 2 — 폴더 트리 행·폴더 카드가 부른다, key는 그
    // 행의 목록 부품 키). Asset Browser 끌기가 아니거나 에셋 위면 Unhandled, 옮길 수 없으면
    // Reject(All·자기 자신·자기 아래·지금 부모·다른 마운트, 동작 진행 중), 아니면 Accept다. 판정을
    // 끌기 장식에도 보인다. OS 파일 끌기는 그 폴더로의 임포트 판정이다(23.5절 세부 5 — 에셋 위면
    // Unhandled로 자산 판에 넘기고, 폴더면 자산 판 강조를 지운 뒤 DragFilesOver).
    ui::DragOverReply DragOverFolder(uint64 key, const ui::DragEvent& event) noexcept override;
    // 끌기가 놓을 곳 행을 나갔다(장식 판정·바닥줄 놓기 문구를 지운다 — 다음 OnDragOver가 다시
    // 정한다).
    void LeaveFolder(const ui::DragEvent& event) noexcept override;
    // key 폴더에 놓는다(처리하면 참): Asset Browser 끌기면 판정이 Accept일 때 놓은 자리에 끌어 놓기
    // 메뉴(Move Here·Copy Here — 36장 STD189)를 열고, OS 파일 끌기면 Import를 시작한다. 처리하지
    // 않으면 거짓이다.
    bool DropOnFolder(uint64 key, const ui::DragEvent& event) noexcept override;
    // 자산 판(빈 자리·에셋 카드에서 올라온 것)의 놓을 곳이다(23.5절 세부 5): OS 파일 끌기만 지금
    // 폴더로의 임포트로 판정·처리하고, 다른 끌기는 Unhandled·거짓이다.
    ui::DragOverReply DragOverArea(const ui::DragEvent& event) noexcept;
    void LeaveArea(const ui::DragEvent& event) noexcept;
    bool DropOnArea(const ui::DragEvent& event) noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    // 창 언어가 바뀌었거나 처음 측정된다: 글자를 받는 부품용 문구를 다시 풀고, 바뀌었으면 경로
    // 막대와 목록을 새로 고친다.
    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;
    void OnUiHostServicesChanged() noexcept override;

private:
    // 글자를 받는 부품용 문구를 붙은 창의 언어로 푼다(트리 밖이면 원문 — ResolveDisplayText).
    // 해석 실패는 Error 로그와 원문 패턴이고 할당 실패만 오류다. 글자가 바뀌었으면 changed.
    Result<void> ResolveLabels(bool& changed) noexcept;
    Result<void> BuildActions() noexcept;
    // 범위 명령 목록을 만들어 Generic Rename·Duplicate·Delete·Undo·Redo를 매핑한다(Initialize —
    // 26.5절 4).
    Result<void> BuildCommands() noexcept;
    // Asset Browser 셋 목록을 만들어 Reference Viewer...를 매핑한다(33.14절 4 — 셋이 없으면 Warning
    // 뒤 목록 없이).
    Result<void> BuildBrowserCommands() noexcept;
    // 고른 에셋(폴더 빼고)이 하나 이상이고 셸 열기 연결이 있는지다.
    bool CanShowSelectionReferences() noexcept;
    // 고른 에셋 전부를 뿌리로 Reference Viewer를 연다(실패는 Warning).
    void ShowSelectionReferences() noexcept;
    // 고른 에셋 가운데 보기 순서로 첫 미리듣기 있는 에셋이다(Space — UE LoadFirstValid, 없으면
    // null). asset은 그 에셋이다. 포인터는 종류 등록부가 바뀌기 전까지만 쓴다.
    const AssetPreview* SelectedPreview(AssetId& asset) const noexcept;
    void PreviewSelection() noexcept;
    // 명령을 부른 사용자다(Application::LastInputUser — 화면 트리 밖이면 0).
    uint32 CommandUser() const noexcept;
    // 범위 목록 바인딩의 표시 단축키다(목록이 없으면 빈 chord — STD89).
    ui::KeyChord ShortcutOf(Guid id) const noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    // 등록 메뉴 name을 이 본체를 문맥 객체로 채운 메뉴 판이다(owner는 메뉴를 여는 anchor).
    Result<SharedPtr<ui::Element>> MakeRegisteredMenu(StringView name,
                                                      ui::MenuAnchor& owner) noexcept;
    // Add 단추 메뉴다(33.12절 4 — `AssetBrowser.AddNewContextMenu`, 지금 폴더 대상).
    Result<SharedPtr<ui::Element>> MakeAddMenu() noexcept;
    Result<void> OpenContextMenu(Vec2 local, uint64 key, uint32 user) noexcept;
    AssetBrowserAssetRow* AssetRowFor(uint64 key) const noexcept;
    // 창 좌표 아래 항목 키다(없으면 0).
    uint64 AssetKeyAt(Vec2 window) const noexcept;
    // 목록 부품 키의 논리 경로다(폴더 카드는 폴더 경로, 모르면 빈 값).
    StringView PathOfKey(uint64 key) const noexcept;
    // 고른 에셋 경로들이다(폴더 카드가 섞였거나 고른 것이 없으면 거짓).
    bool SelectedAssetPaths(Array<StringView>& out) const noexcept;
    // 동작 시작 전에 모델이 세션보다 뒤졌으면 다시 만든다(대화상자가 최신 색인을 보게).
    void RebuildIfStale() noexcept;
    void OnActionDone(const AssetBrowserActionResult& result) noexcept;
    // key를 보이게 하고(rename이면 이름 편집도) 행이 생긴 배치 끝에서 마친다.
    void RequestReveal(uint64 key, bool rename, uint32 user) noexcept;
    // 배치 끝 대기 동작이다(22.5절 ST8a5b 7).
    void RunPending() noexcept;
    // 이름 바꾸기를 시작한다(CommitRename이 거른 뒤).
    void StartRename(uint64 key, StringView name) noexcept;
    // 자산 보기 행 끌기 시작이다(목록 SetOnRowDragDetected — 22.5절 ST8a5c 1): 누른 항목이 선택에
    // 있으면 고른 것 전부(보기 순서), 아니면 그것만 끈다. 마운트 뿌리 카드가 섞였거나 동작 진행
    // 중이면 끌지 않는다.
    ui::PointerReply BeginAssetDrag(uint64 key, const ui::PointerEvent& event) noexcept;
    // 놓을 곳 행 키의 폴더다(All·에셋·모르는 키는 AssetBrowserNoFolder — asset은 에셋 항목
    // 키인지다).
    uint32 DropFolderOfKey(uint64 key, bool& asset) const noexcept;
    // 끌어 놓기 메뉴를 local(본체 좌표)에 연다(36장 36.3절 21): paths와 folder 경로를 복사해 두고
    // 메뉴가 그것으로 채운다. 오류: 모르는 폴더·빈 paths InvalidArgument, 할당 실패, 메뉴 열기의
    // 오류.
    Result<void> OpenDropMenu(Vec2 local, uint32 folder, Span<const StringView> paths,
                              uint32 user) noexcept;
    // 끌어 놓기 메뉴 묶음을 채운다(머리 "Move/Copy to {Folder}", 되는 항목이 있을 때만 각 행 —
    // 복사가 되면 Copy Here 뒤 Advanced Copy Here).
    void FillDropMenu(ui::MenuBuilder& menu) noexcept;
    // 끌어 놓기 메뉴 행이다: 지금 모델로 항목마다 다시 판정해 안 되는 것은 건너뛰고(Warning·실패
    // 알림) 나머지를 action(Move·Copy·AdvancedCopy)의 MoveTo·CopyTo·AdvancedCopy로 한다.
    void RunDrop(AssetBrowserActionKind action) noexcept;
    void OnDropDone(const AssetBrowserActionResult& result) noexcept;
    // Advanced Copy Here다(36장 36.3절 23): 셸 저장 물음(ShellContentSaving::ConfirmSaveDirty —
    // 서비스가 없으면 바로) 뒤 RunDrop(AdvancedCopy). 물음을 취소하면 아무것도 하지 않는다.
    void RunAdvancedCopy() noexcept;
    // Advanced Copy 결과다: 복사했으면 성공 알림("Advanced content copy completed successfully!")
    // 뒤 다른 동작과 같이 고른다.
    void OnAdvancedCopyDone(const AssetBrowserActionResult& result) noexcept;
    // 끌어 놓기 결과 알림이다(UE "{Count} item(s) moved to '.../{Folder}'").
    void NotifyDrop(usize count) noexcept;
    // 끌어 놓기 대상 폴더의 표시 문구다(모델에 없으면 경로 마지막 구성 요소 값).
    Text DropFolderText() const noexcept;
    // keys[0]의 폴더로 가서 그 폴더에 든 keys를 모두 고르고 keys[0]을 보이게 한다. 그 폴더가 숨긴
    // 콘텐츠면 가린 설정(Show Engine Content·Show Plugin Content)을 켜고 알리고, 그 폴더 항목이
    // 형식 필터에 가려졌으면 필터를 푼다. 오류: 빈 keys InvalidArgument, 첫 키가 모델에 없음·그
    // 폴더 항목이 필터를 풀어도 목록에 없음 NotFound, 고르기 실패(그 항목만 빠지고 나머지는 고른다
    // — Warning).
    Result<void> ShowInFolder(Span<const uint64> keys) noexcept;
    // 찾아가기가 콘텐츠 보이기 설정을 켰다는 알림이다(UE "To show this asset, the following setting
    // has been changed ..." — engine은 Show Engine Content, plugins는 Show Plugin Content를 켰는지,
    // 적어도 하나는 참이다. 알림 서비스가 없으면 Info).
    void NotifyContentShown(usize count, bool engine, bool plugins) noexcept;
    // 두 설정을 함께 바꾼다(SetShowEngineContent·SetShowPluginContent).
    void SetShownContent(bool engine, bool plugins) noexcept;
    // 고른 것의 조작이다(AssetBrowserViewItems.cpp — UE FAssetContextMenu와
    // FContentBrowserCommands). 폴더 하나면 그 폴더로 가고, 아니면 고른 에셋을 모두 연다.
    bool HasSelection() const noexcept;
    bool CanOpenSelection() const noexcept;
    // Edit 항목의 툴팁이다. 고른 에셋 하나에 편집기가 없으면 그 까닭이다.
    Text SelectionEditToolTip() noexcept;
    void OpenSelection() noexcept;
    // 쓸 수 있는 에셋을 저장한다. 바뀌지 않은 것은 건너뛴다.
    bool CanSaveSelection() const noexcept;
    void SaveSelection() noexcept;
    // 지금 폴더의 위 폴더로 간다. 마운트 뿌리의 위는 All이다.
    void OpenParentFolder() noexcept;
    void ShowSelectionInFolder() noexcept;
    // 고른 에셋의 경로를 한 줄씩 복사한다. 폴더를 골랐으면 폴더 경로다.
    void CopySelectionPaths() noexcept;
    // 고른 에셋의 패키지 파일 절대 경로다(보기 순서, 파일이 없는 파생 에셋은 빠진다). 하나도 없으면
    // 거짓이다.
    bool SelectionFiles(Array<String>& out) const noexcept;
    void ShowSelectionInExplorer() noexcept;
    void CopySelectionFiles() noexcept;
    // 고른 에셋의 원본 파일을 폴더에서 보이거나(external이 거짓) 연결된 앱으로 연다.
    void OpenSelectionSources(bool external) noexcept;
    void WriteClipboard(StringView text) noexcept;
    void FillItemMenuSection(AssetBrowserMenuSection section, ui::MenuBuilder& menu) noexcept;
    // 고른 것의 공통 종류 메뉴 이름이다(33.11절 3 — 모두 에셋이고 공통 종류 메뉴가 등록됐을 때만
    // 참, 메뉴를 못 구하는 이상은 Warning).
    bool SelectionKindMenu(String& out) const noexcept;
    // 고른 에셋마다 참조 글 한 줄(`<도구 이름>'<경로>'`, 보기 순서, 줄바꿈으로 잇는다)이다(33.11절
    // 4 — 폴더는 빼고, 고른 에셋이 없으면 거짓).
    bool SelectionReferenceText(String& out) const noexcept;
    void CopyReferences() noexcept;
    bool CheckActions() noexcept;
    // 끌어 놓기 메뉴 검사다(36장 36.4절): 엔진 콘텐츠 에셋을 마운트 뿌리에 놓는 판정은 Move만,
    // `/Game`에 놓는 판정은 Copy만이고, 메뉴가 만들어져 열리며 AssetBrowserDropMenu.ppm으로
    // 캡처된다. 실행하지는 않는다(엔진 콘텐츠를 바꾸지 않는다). 실패마다 Error.
    bool CheckDropMenu(const PanelSelfCheckContext& context) noexcept;
    // 에셋 기본 조작 검사다(36장 36.3절 22 PA1e — self-test 프로젝트의 /Game을 바꾼다): 끌어 놓기
    // Move Here·Copy Here(에셋·같은 폴더·폴더), 이름 바꾸기, 복제, 삭제와 그 Undo·Redo를 사람이
    // 쓰는 길로 부르고 디스크·색인·화면을 함께 본다(AssetBrowserViewBasicChecks.cpp). 실패마다
    // Error.
    bool CheckBasicOperations(const PanelSelfCheckContext& context) noexcept;
    // self-test가 `/Game` 바로 아래 만든 폴더(NewFolder·SelfTestFolder·SelfTestTreeFolder·A·B)를
    // 폴더 Delete 흐름으로 지우고 디스크·보기에 남지 않았는지 본다(36.3절 22 정리). 실패마다 Error.
    bool CleanUpSelfTestContent() noexcept;
    // 문맥 메뉴 등록부 검사다(25장 25.6절 — 묶음 순서).
    bool CheckContextMenus() noexcept;
    // 셸 에셋 브라우저 연결 검사다(29장 ST6b3d 세부 5): 셸 서비스로 찾아가면 그 에셋이 골라지고
    // SelectedAssets가 그 id를 돌려준다.
    bool CheckBrowsing() noexcept;
    // 찾아간 에셋을 가리는 형식 필터를 푸는지 본다. 한 폴더에 형식이 다른 색인된 에셋 둘이 있어야
    // 한다. required면 없을 때 실패하고, 아니면 로그를 남기고 건너뛴다.
    bool CheckTypeFilterBrowse(bool required) noexcept;
    // 보기 모델의 at번째 항목이 색인된 에셋이면 그 id, 아니면 빈 id다.
    AssetId IndexedAssetAt(usize at) const noexcept;
    // self-test 임포트 검사다(23.5절 세부 6 — self-test 프로젝트의 /Game을 바꾼다): 켜짐, 원본 TGA,
    // OS 끌기 판정·놓기, undo·redo·reimport.
    bool CheckImport() noexcept;
    // self-test 임포트 창 검사다(23.10절 9 — 콘텐츠를 바꾸지 않는다): 처음 값, Import 꺼짐, Reset,
    // 시퀀스 확인란, Import·Cancel 답, 창 캡처.
    bool CheckImportOptions(const PanelSelfCheckContext& context) noexcept;
    // self-test New Level 검사다(24.5절 세부 9 — self-test 프로젝트의 /Game을 바꾼다): 켜짐,
    // 만들기· 이름 편집 마커, 레벨 형식 여는 쪽, undo.
    // self-test 새 에셋 검사다(33.12절 6 — self-test 프로젝트의 /Game을 바꾼다): 켜짐, 임시
    // 항목·이름 편집, Esc 버림, Enter 만듦·고름, undo.
    bool CheckNewAsset() noexcept;
    // key가 이름 짓는 중인 새 에셋 임시 항목인지다.
    bool IsPendingCreate(uint64 key) const noexcept;
    // 임시 항목을 끝낸다(create면 name으로 만들고, 아니면 버린다 — 어느 쪽이든 모델을 다시 만든다).
    void FinishCreateAsset(StringView name, bool create) noexcept;
    // 지금 폴더에 name(차 있으면 뒤에 번호)인 임시 항목을 넣고 이름 편집을 연다. 확정하면
    // create로 만든다(비면 종류의 만드는 함수). 오류: 형식 칸이 없음 InvalidArgument, 모델·할당
    // 오류.
    Result<void> AddCreateItem(TypeId type, StringView name, AssetCreator&& create,
                               uint32 user) noexcept;
    void ClearCreate() noexcept;
    // 모델을 다시 만든 뒤 임시 항목을 다시 넣는다(못 넣으면 Warning 뒤 버린다).
    void RestorePendingCreate() noexcept;
    // 다시 만든 뒤 임시 항목의 이름 편집이 끊겼으면 다시 연다(보기에 없으면 버린다).
    void KeepCreateEditing() noexcept;
    // Add 메뉴의 새 에셋 항목이다(basic이면 Basic 범주 종류, 아니면 범주 하위 메뉴). folderKey는
    // 대상 폴더 viewKey다(0이면 지금 폴더 — 다른 폴더면 누를 때 그 폴더로 간 뒤 만든다).
    void FillNewAssetEntries(ui::MenuBuilder& menu, bool basic, uint64 folderKey) noexcept;

    // 폴더 트리·폴더 메뉴다(36장 STD182·STD183 — AssetBrowserViewFolders.cpp).
    // key가 이름 짓는 중인 새 폴더 임시 항목인지다.
    bool IsPendingFolder(uint64 key) const noexcept;
    // key(폴더 viewKey, 0이면 지금 폴더)의 폴더 번호다(All·에셋·모르는 키면 AssetBrowserNoFolder).
    uint32 FolderOfKey(uint64 key) const noexcept;
    // 임시 폴더를 끝낸다(create면 name으로 만들고, 아니면 버린다 — 어느 쪽이든 모델을 다시
    // 만든다).
    void FinishCreateFolder(StringView name, bool create) noexcept;
    void ClearFolderCreate() noexcept;
    // 모델을 다시 만든 뒤 임시 폴더를 다시 넣는다(부모가 사라졌으면 Info 뒤 버린다).
    void RestorePendingFolder() noexcept;
    // 다시 만든 뒤 임시 폴더의 이름 편집이 끊겼으면 다시 연다(보기에 없으면 버린다).
    void KeepFolderEditing() noexcept;
    // 폴더 만들기 동작이 끝났다(navigate면 그 폴더로 가고, 아니면 자산 보기에서 고른다 — user의
    // 초점).
    void OnFolderCreated(const AssetBrowserActionResult& result, bool navigate,
                         uint32 user) noexcept;
    // 트리 행 key를 보이게 하고(rename이면 이름 편집도) 행이 생긴 배치 끝에서 마친다.
    void RequestTreeReveal(uint64 key, bool rename, uint32 user) noexcept;
    void RunTreePending() noexcept;
    AssetBrowserFolderRow* FolderRowFor(uint64 key) const noexcept;
    // 창 좌표 아래 트리 행 키다(없으면 0).
    uint64 FolderKeyAt(Vec2 window) const noexcept;
    // 폴더 트리에서 폴더 이름 바꾸기를 연다(켜짐은 CanRenameFolder).
    bool CanRenameFolder(uint32 folder) const noexcept;
    void BeginFolderRename(uint32 folder, uint32 user) noexcept;
    // F2(Generic Rename)다: 마지막으로 누른 곳이 폴더 트리면 지금 폴더, 아니면 고른 항목이다.
    bool CanRenameFocused() const noexcept;
    void RenameFocused(uint32 user) noexcept;
    // 트리 오른쪽 놓음이다(누른 행으로 가서 폴더 메뉴를 연다 — 36.3절 2).
    void OpenTreeMenu(Vec2 window, uint32 user) noexcept;
    // 자산 보기에서 고른 것이 모두 폴더 카드인지다(하나 이상).
    bool SelectionIsFolders() const noexcept;
    // 폴더 메뉴 대상이다(트리면 그 행 폴더 하나, 자산 보기면 고른 폴더 카드 — 보기 순서).
    bool MenuFolders(Array<uint32>& out) const noexcept;
    void FillFolderMenuSection(AssetBrowserMenuSection section, ui::MenuBuilder& menu) noexcept;
    // Add/Import Content 하위 메뉴다(Import·Basic·Advanced — folderKey 대상).
    void FillFolderAddMenu(ui::MenuBuilder& menu, uint64 folderKey) noexcept;
    // 메뉴 대상 폴더로 간다(0이거나 이미 지금 폴더면 그대로 — 못 가면 거짓).
    bool EnterMenuFolder(uint64 folderKey) noexcept;
    // folder의 디스크 폴더 경로다(마운트 콘텐츠 폴더 + 상대 경로 — 모르면 거짓).
    bool FolderDiskPath(uint32 folder, String& out) const noexcept;
    bool CanShowFolderInExplorer(uint32 folder) const noexcept;
    void ShowFolderInExplorer(uint32 folder) noexcept;
    void CopyFolderPaths() noexcept;
    // 메뉴 대상 폴더 아래 에셋 id다(보기 순서와 상관없이 색인 순 — 없으면 빈 목록).
    Result<void> MenuFolderAssets(Array<AssetId>& out) noexcept;
    bool CanShowFolderReferences() noexcept;
    void ShowFolderReferences() noexcept;
    // folders 아래 저장할 것이 있는지와 저장이다(36.3절 13 — 셸 저장 서비스로).
    // 폴더가 모두 쓸 수 있는 콘텐츠(UE bCanBeModified)인지다. 아니면 폴더 메뉴에
    // Save All·Delete가 없다(36.3절 13).
    bool AreFoldersModifiable(Span<const uint32> folders) const noexcept;
    bool CanSaveFolders(Span<const uint32> folders) const noexcept;
    void SaveFolders(Span<const uint32> folders) noexcept;
    // folders를 지울 수 있는지다(36.3절 12 — 동작이 쉬고, 모두 쓸 수 있는 콘텐츠이며 마운트
    // 뿌리·임시 폴더가 아니다).
    bool CanDeleteFolders(Span<const uint32> folders) const noexcept;
    // folders와 그 안 에셋·하위 폴더를 지운다(AssetBrowserActions::DeleteFolders). folders는
    // RebuildIfStale 뒤에 정한 모델 번호여야 한다(이 함수는 다시 짓지 않는다).
    void DeleteFolders(Span<const uint32> folders) noexcept;
    // Delete(Generic Delete)다: 마지막으로 누른 곳이 폴더 트리면 지금 폴더, 자산 보기에서 폴더
    // 카드만 골랐으면 그 폴더들, 아니면 고른 에셋이다(F2와 같은 규칙).
    bool CanDeleteFocused() const noexcept;
    void DeleteFocused() noexcept;
    // 자산 보기에서 고른 폴더 카드들이다(보기 순서 — 폴더 카드만 골랐을 때만).
    bool SelectedFolders(Array<uint32>& out) const noexcept;
    // self-test 폴더 트리 검사다(36.4절 — 메뉴 켜짐, 트리 임시 폴더 Esc·Enter, 트리 이름 바꾸기,
    // 트리 Delete(뿌리 꺼짐·빈 폴더 바로 삭제 → 조상으로·Undo), 폴더 메뉴 캡처 둘).
    bool CheckFolderTree(const PanelSelfCheckContext& context) noexcept;
    // 모델을 다시 만들고 보기를 맞춘다(Rebuild 본체 — 임시 항목은 Rebuild가 이어 붙인다).
    void RebuildView() noexcept;
    // self-test Add 메뉴·New Folder 검사다(33.12절 6 — self-test 프로젝트의 /Game을 바꾼다): 메뉴
    // 묶음, 켜짐, 만들기·고르기·이름 편집, 이름 확정, Add 메뉴 캡처.
    bool CheckNewFolder(const PanelSelfCheckContext& context) noexcept;
    // 배치 끝 대기 동작(보이기·이름 편집)이 끝날 때까지 배치한다(self-test — 배치되지 않았으면
    // 정한 크기로, 많아야 AssetBrowserRevealMaxArranges + 1번).
    void ArrangePendingForSelfTest() noexcept;
    // key의 폴더(0이면 지금 폴더) 논리 경로다(All·모르는 키면 빈 값).
    StringView FolderPathAt(uint64 key) const noexcept;
    // Add 단추 툴팁을 지금 폴더로 맞춘다(쓸 수 있으면 "Create new content in …", 아니면 "Cannot
    // write to path …" — UE GetAddNewToolTipText).
    void UpdateAddToolTip() noexcept;
    // 미리듣기 검사다(Docs/Design/AudioSystem 3.60.5절): 명령과 기본 키, 미리듣기 없는 선택은
    // 꺼짐, 미리듣기 있는 에셋이 있으면 Space 재생·정지, 타일 단추 부품과 메뉴 문맥이다. 시험
    // 에셋이 있는 검사(sampleAssets)면 재생 단추와 메뉴를 캡처하고, 그런 에셋이 없으면 실패다.
    bool CheckPreview(const PanelSelfCheckContext& context) noexcept;
    // context.menuAsset의 문맥 메뉴를 열어 캡처하고 닫는다(Docs/Design/RocksStrata 58.6절).
    bool CaptureAssetMenu(const PanelSelfCheckContext& context) noexcept;
    // 종류 등록부 검사다(33장 33.5절 — 형식 칸·Filters 범주 메뉴, 캡처).
    bool CheckKinds(const PanelSelfCheckContext& context) noexcept;
    // 타일 썸네일 검사다(52.6절 — 텍스처 폴더의 그림이 모두 나타남, 캡처).
    bool CheckThumbnails(const PanelSelfCheckContext& context) noexcept;
    // 가장 작은 타일과 가장 큰 타일을 찍고 이름의 보임을 본다(지금 폴더 — 끝나면 크기를 되돌린다).
    bool CheckThumbnailSizes(const PanelSelfCheckContext& context) noexcept;
    // asset이 있는 폴더 하나를 열고 그림이 모두 나타나면 capture에 찍는다.
    bool CheckThumbnailFolder(const PanelSelfCheckContext& context, StringView asset,
                              StringView capture) noexcept;

    // 에셋 보기 위의 도구 막대다(22.5.1절): Add·Save All·뒤로·앞으로·경로 줄과 필터·검색·잠금 줄,
    // 오른쪽 위의 배치 단추와 설정 단추다.
    Result<SharedPtr<ui::Element>> MakeToolbar() noexcept;
    Result<SharedPtr<ui::Element>> MakePathRow() noexcept;
    // 경로 줄의 crumb번째 조각 뒤 화살표의 메뉴다(보이는 하위 폴더). 하위 폴더가 없으면 NotFound다.
    Result<SharedPtr<ui::Element>> MakePathMenu(usize crumb) noexcept;
    Result<SharedPtr<ui::Element>> MakeSearchRow() noexcept;
    Result<SharedPtr<ui::MenuAnchor>> MakeSettingsButton() noexcept;
    Result<SharedPtr<ui::MenuAnchor>> MakeFilterButton() noexcept;
    Result<SharedPtr<ui::ActionButton>> MakeToolButton(ui::ActionButtonKind kind,
                                                       ui::VectorImageKey icon, const Text& label,
                                                       Delegate<void()>&& clicked) noexcept;
    // 막대 판이다(서랍이면 바탕을 칠하지 않는다).
    Result<SharedPtr<ui::Element>> MakeBarPanel(const SharedPtr<ui::Element>& content,
                                                Vec4 padding) noexcept;
    // 항목 수를 보이는 아래 막대를 column 끝에 더한다.
    Result<void> AddFooter(ui::VerticalStack& column,
                           const SharedPtr<ui::TextLabel>& label) noexcept;
    Result<SharedPtr<ui::ActionButton>> MakeAddButton() noexcept;
    // 지금 폴더가 임포트 대상이면 그 논리 경로, 아니면 빈 값이다.
    StringView ImportFolderPath() const noexcept;
    // folderPath(논리 경로)로 지금 임포트를 시작할 수 있는지다(쓸 수 있는 콘텐츠 아래, 세션
    // CanImport, 동작·대화상자 쉼).
    bool CanImportInto(StringView folderPath) const noexcept;
    // 검색과 형식 필터를 비우고 folder로 간다(Show in Folder와 같다).
    void ShowUnfiltered(uint32 folder) noexcept;
    // OS 파일 끌기를 folder로의 임포트로 판정한다(23.5절 세부 5): 임포트할 수 있고 받을 파일이
    // 있으면(경로를 아직 모르면 파일 수 조건 없이) Accept, 아니면 Reject다. 바닥줄 놓기 문구도
    // 맞춘다.
    ui::DragOverReply DragFilesOver(uint32 folder, const ui::OsFileDragOperation& files) noexcept;
    // OS 파일을 folder에 놓는다(다시 판정해 Accept면 놓은 파일 전부로 Import를 시작하고 참).
    bool DropFiles(uint32 folder, const ui::DragEvent& event) noexcept;
    // 바닥줄을 "Import N files"로 바꾼다(0이면 원래 문구 — 같은 값이면 하지 않는다).
    void ShowDropFooter(usize count) noexcept;
    // 두 자산 판의 놓을 곳 표시를 지운다(폴더 카드·트리 폴더 행이 받았다).
    void ResetAreaDropHints() noexcept;
    // path가 쓸 수 있는 콘텐츠의 에셋이고 색인 요약상 소유 기록인지다.
    bool IsImportOwned(StringView path) const noexcept;
    // path의 에셋 타입이다(색인에 없으면 0).
    TypeId AssetTypeAt(StringView path) const noexcept;
    void RequestFileDialog(AssetBrowserFileDialogPurpose purpose, StringView target) noexcept;
    void OnFilesPicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    void ShowDialogFailure(AssetBrowserFileDialogPurpose purpose, ErrorCode error) noexcept;
    Result<void> BuildSources() noexcept;
    Result<void> BuildAssetPanel() noexcept;
    // 프로젝트 영역의 제목이다(기술자 파일 이름, 엔진 전용이면 Engine).
    Text ProjectAreaTitle() const noexcept;
    // 영역의 펼침과 보이기에 맞춰 칸의 크기 규칙을 바꾼다.
    void ApplyAreaSizing() noexcept;
    void ApplyProjectExpansion(bool expanded) noexcept;
    void ResizeSources(float width) noexcept;
    void ShowSourcesPanel(bool show) noexcept;
    // 트리 행에서 이름을 짓기 전에 소스 패널과 프로젝트 영역을 보이고 폴더 검색을 비운다.
    void RevealFolderTree() noexcept;
    // 폴더 검색에 맞는 폴더와 그 조상을 다시 센다(글이 비면 모두 보인다).
    void UpdateFolderMatches() noexcept;
    // 트리에 보이는 폴더인지다(보이기 설정과 폴더 검색).
    bool IsFolderListed(uint32 folder) const noexcept;
    bool CheckSourcesPanel() noexcept;
    bool CheckFavorites() noexcept;
    // Favorites 영역이다(22.5.2절): 즐겨 찾는 폴더 목록을 다시 만들고, 지금 폴더면 고른다.
    Result<SharedPtr<AssetBrowserSourceArea>> MakeFavoritesArea() noexcept;
    void RefreshFavorites() noexcept;
    void ShowFavoritesArea(bool show) noexcept;
    void AddFavoriteMenu(ui::MenuBuilder& menu, Span<const uint32> folders) noexcept;
    void AddShowFavoritesEntry(ui::MenuBuilder& menu) noexcept;
    // Settings 메뉴의 Show 묶음과 Manage 묶음이다.
    void AddShowMenu(ui::MenuBuilder& menu) noexcept;
    void AddLockMenu(ui::MenuBuilder& menu) noexcept;
    // 바뀐 레벨과 에셋을 묻고 저장한다(Save All 단추).
    void SaveModified() noexcept;
    Result<SharedPtr<ui::Element>> MakeFiltersMenu() noexcept;
    // 형식 칸이 Filters 메뉴에 보이는지다(종류가 있거나 색인에 있거나 켜 둔 형식 — 33장 STD149).
    bool IsFilterListed(const AssetBrowserType& type) const noexcept;
    // category 범주 하위 메뉴를 채운다(그 범주의 보이는 형식, 표시 이름 순).
    Result<void> FillCategoryFilters(ui::MenuBuilder& menu, uint32 category) noexcept;
    // 형식 필터 하나를 켜고 끄는 메뉴 동작이다(name은 형식 칸 문자열 — 칸 캐시가 메뉴보다 오래
    // 산다).
    ui::MenuAction TypeFilterAction(StringView name) noexcept;
    Result<SharedPtr<ui::Element>> MakeSettingsMenu() noexcept;
    // Settings 메뉴의 Thumbnails 묶음을 더한다.
    void AddThumbnailMenu(ui::MenuBuilder& menu) noexcept;
    void AttachPreferences() noexcept;
    // 타일 폭과 높이를 지금 크기로 정한다.
    void ApplyTileSize() noexcept;
    // 타일 위의 Ctrl+휠이면 크기를 한 단계 바꾸고 참이다.
    bool ResizeByWheel(const ui::PointerEvent& event) noexcept;
    // 모델을 다시 만들고 키로 지금 폴더·이력·선택·스크롤을 되찾는다(22.5절 ST8a4 10).
    void Rebuild() noexcept;
    // 목록을 다시 모아 보기에 채운다(keepScroll이면 맨 위 항목 키로 스크롤을 되돌린다).
    void RefreshAssets(bool keepScroll) noexcept;
    void SyncFolderTree() noexcept;
    void SyncPath() noexcept;
    void UpdateFooter() noexcept;
    // 보이는 행의 저장 안 된 표시를 지금 상태로 맞춘다(바뀐 행만 다시 그린다).
    void RefreshUnsavedMarks() noexcept;
    // 보일 것이 없으면 까닭과 할 일을 적는다.
    void UpdateEmptyText() noexcept;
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
    AssetKindRegistry* kinds_ = nullptr;
    // 마지막으로 다시 지을 때의 종류 등록부 Revision이다.
    uint64 kindsRevision_ = 0;
    ShellAssetBrowsing* browsing_ = nullptr;
    ShellContentSaving* saving_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    AssetThumbnailService* thumbnails_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    // 글자를 받는 부품(경로 막대)과 열 폭 재기에 쓰는 푼 문구다(ResolveLabels — 붙은 창의 언어).
    String allLabel_;
    String gameRootLabel_;
    String engineRootLabel_;
    String folderTypeName_;
    AssetBrowserModel model_;
    SharedPtr<AssetBrowserFolderSource> folderSource_;
    SharedPtr<AssetBrowserAssetSource> tileSource_;
    SharedPtr<AssetBrowserAssetSource> listSource_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::ActionButton> add_;
    SharedPtr<ui::ActionButton> back_;
    SharedPtr<ui::ActionButton> forward_;
    SharedPtr<ui::ActionButton> lock_;
    SharedPtr<ui::Breadcrumb> path_;
    SharedPtr<ui::MenuAnchor> settings_;
    SharedPtr<ui::Element> barEnd_;
    SharedPtr<ui::Splitter> splitter_;
    // 소스 패널이다: 폭을 정하는 상자, 영역을 세로로 쌓은 막대, 프로젝트 영역.
    SharedPtr<ui::SizeBox> sourcesBox_;
    SharedPtr<ui::Splitter> sourceAreas_;
    SharedPtr<AssetBrowserSourceArea> projectArea_;
    SharedPtr<AssetBrowserSourceArea> favoritesArea_;
    SharedPtr<AssetBrowserFavoriteSource> favoriteSource_;
    SharedPtr<ui::TreeView> favoriteTree_;
    float sourcesWidth_ = 0.0f;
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
    SharedPtr<ui::MenuAnchor> contextMenu_;
    MenuRegistry* menus_ = nullptr;
    EditorCommands* shellCommands_ = nullptr;
    SharedPtr<ui::CommandList> commands_;
    // Asset Browser 셋 목록이다(키는 Generic 다음에 본다).
    SharedPtr<ui::CommandList> browserCommands_;
    SharedPtr<AssetBrowserDialogPrompter> prompter_;
    SharedPtr<AssetBrowserActions> actions_;
    // 파일 열기 대화상자다(시스템 모달 task가 약하게 잡는다).
    SharedPtr<ImportFileDialog> importDialog_;
    // 문맥 메뉴를 연 항목 키(빈 자리 0)와 사용자다.
    uint64 menuKey_ = 0;
    uint32 menuUser_ = 0;
    // 에셋 문맥 메뉴에 싣는 고른 에셋이다(메뉴가 가리키므로 여기서 쥔다 — 다음 메뉴에서 바뀐다).
    Array<AssetId> menuAssets_;
    AssetContextMenuContext menuSelection_;
    // 끌어 놓기 메뉴다(36장 STD189): 메뉴가 그것인지, 끈 경로들·대상 폴더 경로, 고른 동작이
    // 복사인지(결과 알림 문구).
    bool dropMenu_ = false;
    bool dropCopy_ = false;
    Array<String> dropPaths_;
    String dropFolder_;
    // 진행 중 동작을 시작한 사용자다(복제 뒤 이름 편집 초점).
    uint32 actionUser_ = 0;
    // 배치 끝 대기 동작이다(키 0이면 없음).
    uint64 pendingKey_ = 0;
    uint32 pendingUser_ = 0;
    uint32 pendingArranges_ = 0;
    bool pendingRename_ = false;
    // 본체 배치 중 들어온 이름 확정이다(행 회수가 편집기 초점을 뺏어 확정한 것 — 배치 끝에서
    // 한다, 키 0이면 없음). arranging_은 본체 Arrange 안인지다.
    uint64 commitKey_ = 0;
    String commitName_;
    // 배치 중 새 에셋 임시 항목의 이름 편집이 끊겼는지다(배치 끝에서 다시 연다).
    bool reopenCreate_ = false;
    // 이름 짓는 중인 새 에셋이다(키 0이면 없음 — 33.12절 5). 폴더는 비교 키, 이름은 임시 항목의
    // 처음 이름이다(모델을 다시 만들면 다시 넣는다).
    TypeId createType_{};
    // 비면 종류의 만드는 함수다.
    AssetCreator createWith_{};
    uint64 createKey_ = 0;
    uint32 createUser_ = 0;
    String createFolderKey_;
    String createName_;
    // 이름 짓는 중인 새 폴더다(키 0이면 없음 — 36장 STD183). 부모는 비교 키, 이름은 임시 폴더의
    // 처음 이름이다(모델을 다시 만들면 다시 넣는다). inTree면 트리 행에서 편집한다.
    uint64 folderCreateKey_ = 0;
    uint32 folderCreateUser_ = 0;
    String folderCreateParentKey_;
    String folderCreateName_;
    bool folderCreateInTree_ = false;
    // 배치 중 임시 폴더의 이름 편집이 끊겼는지다(배치 끝에서 다시 연다).
    bool reopenFolder_ = false;
    // 트리 행 배치 끝 대기 동작이다(키 0이면 없음).
    uint64 treePendingKey_ = 0;
    uint32 treePendingUser_ = 0;
    uint32 treePendingArranges_ = 0;
    bool treePendingRename_ = false;
    // 트리에서 이름 편집을 연 폴더 키다(확정하면 바뀐 폴더로 간다 — renameNavigate_).
    uint64 treeRenameKey_ = 0;
    bool renameNavigate_ = false;
    // 메뉴를 폴더 트리에서 열었는지, 마지막 누름이 폴더 트리였는지다.
    bool menuFromTree_ = false;
    bool pointerInTree_ = false;
    bool arranging_ = false;
    // 지금 폴더 비교 키다(빈 값은 All — 22.5절 ST8a4 3).
    String currentKey_;
    Array<String> history_;
    usize historyIndex_ = 0;
    Array<uint64> shown_;
    String query_;
    // 폴더 검색 글과, 그 글에 맞아 보이는 폴더(폴더 번호 순 — 비면 거르지 않는다), 거르기 전에 펼쳐
    // 있던 폴더다.
    String folderQuery_;
    Array<bool> folderMatches_;
    Array<uint64> expandedBeforeSearch_;
    // 즐겨 찾는 폴더와, 지금 보이는 그 폴더들의 행 키, 영역의 검색 글이다.
    AssetBrowserFavorites favorites_;
    Array<uint64> shownFavorites_;
    String favoriteQuery_;
    // 잠갔는지다(UE처럼 저장하지 않는다 — 찾아가기가 이 보기를 건너뛴다).
    bool locked_ = false;
    // 켜진 형식 이름이다(OR).
    Array<String> typeFilter_;
    config::ConfigContext* settingsContext_ = nullptr;
    AssetBrowserPreferences preferences_;
    // 파일 열기 대화상자를 연 까닭과 대상(폴더 또는 에셋 논리 경로)이다.
    AssetBrowserFileDialogPurpose dialogPurpose_ = AssetBrowserFileDialogPurpose::Import;
    String dialogTarget_;
    AssetBrowserViewMode mode_ = AssetBrowserViewMode::Tiles;
    AssetThumbnailSize thumbnailSize_ = AssetThumbnailSize::Medium;
    // 크기를 바꾼 뒤 배치가 끝날 때까지 맨 위에 둘 타일이다.
    Optional<uint32> topTile_;
    // Ctrl+휠이 아직 한 칸이 되지 않은 나머지다.
    float wheelNotches_ = 0.0f;
    AssetBrowserSortColumn sortColumn_ = AssetBrowserSortColumn::Name;
    bool sortAscending_ = true;
    bool showEngine_ = true;
    // 처음은 켬이다(UE UContentBrowserSettings DisplayPluginFolders).
    bool showPlugins_ = true;
    bool engineOnly_ = false;
    bool syncingFolders_ = false;
    bool switchingView_ = false;
    // 바닥 줄이 말한 수다(self-test).
    usize footerCount_ = 0;
    usize footerSelected_ = 0;
    // 바닥줄이 말하는 OS 끌기 받을 파일 수다(0이면 원래 문구).
    usize footerDrop_ = 0;
    uint64 subscription_ = 0;
    // 저장 안 된 표시를 다시 보는 타이머다(패키지 집합은 바뀜을 알리지 않는다).
    SharedPtr<ui::UiTimer> unsavedTimer_;
    bool initialized_ = false;
    // 목록을 정렬한 언어다(형식 이름 순서는 글자가 그대로여도 언어마다 다르다).
    CultureTag sortedCulture_;
};

} // namespace rocks::editor
