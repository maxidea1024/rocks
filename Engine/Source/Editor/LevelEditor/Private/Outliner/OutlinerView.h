#pragma once

#include "../LevelScript/LevelScriptActorEvent.h"
#include "../Modes/LevelEditCommands.h"
#include "../Selection/LevelDeletion.h"
#include "../Selection/LevelSelection.h"
#include "OutlinerActions.h"
#include "OutlinerModel.h"
#include "OutlinerFolderActions.h"
#include "OutlinerPreferences.h"
#include "OutlinerVisibilityPaint.h"

#include <Core/Containers/HashSet.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Selection/SelectionListener.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {
class Button;
class CommandList;
class HeaderRow;
class MenuAnchor;
class MenuBuilder;
class MessageDialog;
class SearchBox;
class TextLabel;
class TextShaper;
class TreeView;
class UiTimer;
class VerticalStack;
class WrapStack;
struct Platform;
} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class EditorAssetSession;
class EditorCommands;
class EditorLevelSession;
class EditorModeManager;
class EditorNotifications;
class EditorWorldSource;
class EditorWorldView;
class LevelScriptOpener;
class LevelScriptReferences;
class LevelViewportTracker;
class MenuRegistry;
class OutlinerDragOperation;
class OutlinerRow;
class OutlinerRowSource;
class ShellExtensions;
struct PanelSelfCheckContext;
enum class OutlinerMenuSection : uint8;

// Outliner·Attach To 선택기 검색 상자의 힌트다(UE SSceneOutliner "Search...").
inline constexpr TextLiteral OutlinerSearchHintText = Loc("Outliner.SearchHint", "Search...");

// 열 머리의 열 번호다(STD63·STD272 — 보이기 눈, Item Label, Type).
inline constexpr usize OutlinerVisibilityColumn = 0;
inline constexpr usize OutlinerLabelColumn = 1;
inline constexpr usize OutlinerTypeColumn = 2;

// 보이기 눈 열의 그림·크기·툴팁이다(Docs/Design/RocksStrata 44.4.2절 4 — UE SceneOutlinerGutter).
inline constexpr ui::VectorImageKey OutlinerVisibleIcon =
    ui::VectorImageKey::FromPath("Common/Visible");
inline constexpr ui::VectorImageKey OutlinerHiddenIcon =
    ui::VectorImageKey::FromPath("Common/Hidden");
inline constexpr Vec2 OutlinerVisibilityIconSize{16.0f, 16.0f};
inline constexpr TextLiteral OutlinerVisibilityCellToolTipText = Loc(
    "Outliner.Visibility.ToolTip", "Toggles the visibility of this object in the level editor.");

// World 줄 글·아이콘이다(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md 41.4절 2 — UE
// FWorldTreeItem GetWorldDescription·SWorldTreeLabel 툴팁·ClassIcon.World).
inline constexpr TextLiteral OutlinerWorldLabelText =
    Loc("Outliner.World.Label", "{Level} (Editor)");
// 도는 게임의 World다(54.4절 — UE "(Play In Editor)").
inline constexpr TextLiteral OutlinerTryoutWorldLabelText =
    Loc("Outliner.World.TryoutLabel", "{Level} (Tryout)");
// 도는 게임이 둘 이상일 때다. 번호는 게임 창의 제목과 같이 0부터다(57.4절 10).
inline constexpr TextLiteral OutlinerTryoutPlayerWorldLabelText =
    Loc("Outliner.World.TryoutPlayerLabel", "{Level} (Tryout {Number})");

// level에서 도는 player번 게임의 글이다. 함께 도는 플레이어(players)가 하나면 번호가 없다.
Text MakeTryoutWorldLabel(usize players, usize player, const Text& level) noexcept;

inline constexpr TextLiteral OutlinerWorldTypeText = Loc("Outliner.World.Type", "World");
inline constexpr TextLiteral OutlinerWorldToolTipText =
    Loc("Outliner.World.ToolTip", "The {Level} level. Double-click to edit World Settings.");
inline constexpr ui::VectorImageKey OutlinerWorldIcon =
    ui::VectorImageKey::FromPath("ClassIcons/World");
// World 줄 문맥 메뉴 항목이다(41.4절 5 — UE FWorldTreeItem::GenerateContextMenu, 툴팁 없음).
inline constexpr TextLiteral OutlinerBrowseToWorldText =
    Loc("Outliner.World.BrowseToAsset", "Browse to Asset");
inline constexpr TextLiteral OutlinerOpenWorldSettingsText =
    Loc("Outliner.World.WorldSettings", "World Settings");

// Actor 폴더의 아이콘·색·Type 열 글이다(46.5절 — UE FActorFolderTreeItem GetIcon, 자식이 있고
// 펼쳤으면 열린 그림).
inline constexpr ui::VectorImageKey OutlinerFolderIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Folder");
inline constexpr ui::VectorImageKey OutlinerFolderOpenIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/FolderOpen");
inline constexpr ui::VectorImageKey OutlinerCreateFolderIcon =
    ui::VectorImageKey::FromPath("Outliner/CreateFolder");
// 폴더 만들기 단추의 그림 둘레 여백이다(단순 버튼 여백에 더한다, 28×22 — UE SButton 기본
// ContentPadding). 설정 단추는 여백이 없다(20×18 — UE SComboButton).
inline constexpr Vec4 OutlinerCreateFolderPadding{4.0f, 2.0f, 4.0f, 2.0f};
inline constexpr ui::ThemeSlot OutlinerFolderIconColor = ui::ThemeSlot::AccentFolder;
inline constexpr TextLiteral OutlinerFolderTypeText = Loc("Outliner.Folder.Type", "Folder");

// 레벨 스크립트 줄의 툴팁과 문맥 메뉴 항목이다(Docs/Design/LevelScript 11.10절).
inline constexpr TextLiteral OutlinerLevelScriptToolTipText =
    Loc("Outliner.LevelScript.ToolTip",
        "The script that runs this level's events. Select it to edit its properties.");
inline constexpr TextLiteral OutlinerEditLevelScriptText =
    Loc("Outliner.LevelScript.Edit", "Edit Level Script");
inline constexpr TextLiteral OutlinerEditLevelScriptToolTipText =
    Loc("Outliner.LevelScript.Edit.ToolTip", "Opens the level script in the source code editor.");
inline constexpr TextLiteral OutlinerRemoveLevelScriptText =
    Loc("Outliner.LevelScript.Remove", "Remove Level Script");
inline constexpr TextLiteral OutlinerRemoveLevelScriptToolTipText =
    Loc("Outliner.LevelScript.Remove.ToolTip",
        "Removes the level script and its values from this level. The script file is kept.");
// 고른 Actor를 레벨 스크립트에 넣는 Actor Options 항목이다(11.10절 "참조와 이벤트 추가").
inline constexpr TextLiteral OutlinerAddReferenceText =
    Loc("Outliner.LevelScript.AddReference", "Add Reference to Level Script");
inline constexpr TextLiteral OutlinerAddReferenceToolTipText =
    Loc("Outliner.LevelScript.AddReference.ToolTip",
        "Adds a field for this actor to the level script and sets it to this actor.");
inline constexpr TextLiteral OutlinerAddEventText =
    Loc("Outliner.LevelScript.AddEvent", "Add Level Script Event");
inline constexpr TextLiteral OutlinerAddEventToolTipText =
    Loc("Outliner.LevelScript.AddEvent.ToolTip",
        "Adds a handler for an event of this actor to the level script.");

// 현재 폴더 이름 뒤의 표시와 툴팁이다(46.6절 — UE SActorFolderTreeLabel). 이름과 띄우는 것은 행이
// 한다.
inline constexpr TextLiteral OutlinerCurrentFolderText =
    Loc("Outliner.CurrentFolder.Mark", "(Current)");
inline constexpr TextLiteral OutlinerCurrentFolderToolTipText =
    Loc("Outliner.CurrentFolder.Mark.ToolTip",
        "This is your current folder. New actors you create will appear here.");
// 현재 폴더의 이름에 올리면 보이는 글이다(UE ActorFolderIsCurrentDescription).
inline constexpr TextLiteral OutlinerCurrentFolderNameToolTipText =
    Loc("Outliner.CurrentFolder.Name.ToolTip",
        "{Folder}\nThis is your current folder. New actors you create will appear here.");

// Outliner 본체다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD63·STD64·세부 11 — 견본
// OutlinerView 이전, UE SSceneOutliner Actor 보기). 위 줄(검색 상자), 열 머리(눈·Item Label·Type),
// 트리, 바닥 줄(Actor 수·고른 수)을 세로로 두고, 열린 레벨이 없으면 안내 글 "No level is open"만
// 보인다. World 소스 관찰(보는 World 바뀜)과 그 문서 revision 관찰에서 다시 만들기를 한 번 미뤄
// 다음 프레임 타이머에서 모델을 다시 만든다(같은 프레임 여러 변경을 합친다 — 화면 트리에 붙지
// 않았으면 바로 한다). 키가 안정이라 펼침·스크롤은 트리가 이어 간다.
//
// 편집(세부 11 화면): 트리 선택은 문서 선택 집합과 맞춘다(사용자가 바꾸면 Select, 집합이 바뀌면
// 트리를 맞춘다). 이름 바꾸기(Rename 명령·다시 누름)·지우기(Delete 명령)·끌어 부모 바꾸기(행에
// 놓기 Attach, 트리 빈 자리 Detach)·문맥 메뉴 Undo·Redo는 OutlinerActions와 레벨 세션 명령으로
// 한다. Rename·Delete는 셸 Generic 셋을 매핑한 범위 명령 목록이다(26장 STD88 — 키 누름은
// OnKeyEvent가 목록에 Process, 사용자 재지정이 먹는다). 문맥 메뉴는 메뉴 등록부의
// `LevelEditor.Outliner.ContextMenu`를 이 본체(문맥 객체)와 범위 목록(명령 항목)으로 채운다
// (25장 STD82, 26장 STD89 — 동적 묶음은 FillMenuSection).
//
// Tryout이 도는 동안에는 게임 World를 보인다(54장 — SetWorldView). 게임이 Actor를 만들고 지우면
// 모아서 다시 만들고, 구조를 바꾸는 동작(이름·폴더·부착·지우기·보이기)은 꺼진다.
//
// 수명: session과 worldSource는 이 본체보다 오래 산다(셸이 독 영역보다 먼저 만든다 —
// PanelContext::levels). 소멸자가 구독을 푼다. UI 스레드 전용이다.
class OutlinerView final : public ui::Element,
                           private EditorWorldSourceListener,
                           private DocumentListener,
                           private SelectionListener {
    ROCKS_UI_ELEMENT(OutlinerView, ui::Element)

public:
    // 메뉴 채우기 문맥 객체 형식 마커다(MenuFillContext::Find<OutlinerView>).
    static constexpr StringView MenuContextName = "OutlinerView";

    // assets는 STD70 self-test가 레벨을 만들 때만 쓴다(없어도 된다 — 그때 그 검사가 실패한다).
    // session은 편집 레벨이다(레벨 이름과 패키지). worldSource는 목록에 보이고 고칠 World다(54장
    // STD371 — 편집 레벨이면 session과 같다).
    OutlinerView(Allocator& allocator, EditorLevelSession& session, EditorWorldSource& worldSource,
                 SharedPtr<ui::TextShaper> shaper, EditorAssetSession* assets = nullptr) noexcept;
    ~OutlinerView() noexcept override;

    // 부품을 만들고 세션·문서를 구독한 뒤 첫 모델을 만든다. 오류: 할당 실패, 빈 shaper
    // InvalidArgument, 두 번 부르면 AlreadyExists(모델 만들기 실패는 Warning — 빈 트리로 남고 다음
    // 변경에 다시 한다).
    Result<void> Initialize() noexcept;

    // 문맥 메뉴를 채울 메뉴 등록부다(셸 PanelContext::menus — 이 부품보다 오래 산다). null이면 문맥
    // 메뉴가 열리지 않는다(Warning).
    void SetMenus(MenuRegistry* menus) noexcept {
        menus_ = menus;
    }

    // 범위 명령 목록을 만들 셸 명령 등록부다(셸 PanelContext::commands — 이 부품보다 오래 산다,
    // Initialize 전에 준다). null이거나 Generic 셋이 없으면 Initialize가 Warning 뒤 목록 없이
    // 간다(Rename·Delete 키와 명령 항목이 빠진다).
    void SetCommands(EditorCommands* commands) noexcept {
        shellCommands_ = commands;
    }

    // 셸 창 단위 명령 목록이다(셸 PanelContext::mainFrameCommands — Initialize 전에 준다,
    // Docs/Design/RocksStrata 38장 STD207·세부 6). 있으면 레벨이 없을 때 안내 글 아래에 New
    // Level...·Open Level... 단추를 두고 그 명령을 실행한다(켜짐은 명령을 따른다). null이면 단추를
    // 두지 않는다(셸 밖 시험). Initialize 뒤에 주면 Warning 뒤 무시한다(단추가 이미 목록을 잡았다).
    void SetMainFrameCommands(SharedPtr<const ui::CommandList> commands) noexcept;

    // 레벨 편집 메뉴 문맥이다(셸 PanelContext의 levels·types·settings·tryout —
    // Docs/Design/RocksStrata 36장 36.3절 17). 문맥 메뉴를 채울 때 채우기 문맥에 넣는다(배치 묶음
    // Place Actor가 찾는다). 가리키는 것은 셸 수명 동안 산다.
    void SetMenuContext(const LevelEditorMenuContext& context) noexcept {
        menuContext_ = context;
    }

    // 편집 World와 도는 게임의 World 가운데 고르는 것이다(54.4절 — 생성자의 worldSource와 같은
    // 객체, 셸 수명). 설정 메뉴에 World 고르기가 나온다. null이면 worldSource만 보인다(셸 밖 시험).
    void SetWorldView(EditorWorldView* view) noexcept {
        worldView_ = view;
    }

    // 셸 알림이다(54.7절 — 값을 가져온 결과, 셸 모듈 수명). Initialize 전에 단다. null이면 로그에만
    // 남긴다(셸 밖 시험).
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // 지금 도는 게임의 World를 보이는지다.
    bool ShowsTryout() const noexcept;
    // World 줄의 글이다: 편집 World, 게임 World, 도는 게임이 여럿이면 번호가 붙은 게임 World.
    Text WorldLabelText() const noexcept;
    // Actor와 폴더를 만들고 지우고 옮기고 이름을 바꿀 수 있는지다(행·메뉴·단추).
    bool AllowsStructure() const noexcept;

    // 셸 확장이다(World 줄이 World Settings 패널을 연다 — 41장 41.4절 4, 셸 모듈 수명). null이면
    // 그 동작이 Warning 뒤 아무것도 하지 않는다(셸 밖 시험).
    void SetExtensions(ShellExtensions* extensions) noexcept {
        extensions_ = extensions;
    }

    // 레벨 viewport들이다(Actor 줄 더블클릭이 모두 선택에 맞춘다 — 37.15절 3, LevelEditor 모듈
    // 수명). null이면 더블클릭이 카메라를 움직이지 않는다(셸 밖 시험 — viewport가 없는 것과 같다).
    void SetViewports(LevelViewportTracker* viewports) noexcept {
        viewports_ = viewports;
    }

    // 편집 명령을 먼저 물을 편집 모드다(51장 STD336). null이면 모드가 없다. Initialize 전에 부르고,
    // 이 객체보다 오래 산다.
    void SetModes(EditorModeManager* modes) noexcept {
        modes_ = modes;
    }

    // 레벨 스크립트 줄을 여는 명령(두 번 누르기와 Edit Level Script)과 고른 Actor를 레벨
    // 스크립트에 넣는 명령이다(LevelScript 11.10절, LevelEditor 모듈 수명). null이면 열지 않고,
    // 넣는 항목이 없다(셸 밖 시험).
    void SetLevelScripts(LevelScriptOpener* opener, LevelScriptReferences* references) noexcept {
        levelScripts_ = opener;
        levelScriptReferences_ = references;
    }

    // 범위 명령 목록이다(없을 수 있다 — self-test·문맥 메뉴).
    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    // 문맥 메뉴 동적 묶음 하나를 채운다(등록부가 부른다 — 25장 STD82). 기록 제목과 범위 목록의
    // 단축키를 따른다.
    void FillMenuSection(OutlinerMenuSection section, ui::MenuBuilder& menu) noexcept;

    // 셸 self-test 검사다(24.5절 세부 7). 실패한 검사마다 Error 로그다. 레벨이 없으면 안내 글만
    // 보이는지, 있으면 모델 뿌리가 모두 트리에 있는지·바닥 줄 수가 맞는지·트리 선택이 문서 선택과
    // 같은지 본다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    // 트리를 마지막으로 맞춘 문서 선택의 Actor다(접혀 보이지 않는 것도 있다).
    Span<const ObjectHandle> SyncedActors() const noexcept {
        return syncedActors_.View();
    }

    const OutlinerModel& Model() const noexcept {
        return model_;
    }

    ui::TreeView* Tree() const noexcept;
    ui::HeaderRow* Header() const noexcept;
    ui::SearchBox* Search() const noexcept;
    ui::MenuAnchor* ContextMenu() const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 검색 상자·이름 편집 상자의 클립보드다(플랫폼 창 모듈).
    static ui::Platform ClipboardPlatform() noexcept;

    // type의 클래스 아이콘이다(41장 41.4절 2 — 배치 목록과 같은 표, TypeId마다 기억한다). 타입
    // 등록부가 없거나 찾지 못하면 Actor 아이콘이다(Warning 한 번 — 실패는 기억하지 않는다).
    ui::VectorImageKey ClassIcon(TypeId type) noexcept;

    // 지금 바닥 줄의 수다(self-test — 거르기에 든 Actor·고른 수).
    OutlinerActorCounts FooterCounts() const noexcept {
        return footerCounts_;
    }

    uint32 FooterSelected() const noexcept {
        return footerSelected_;
    }

    // 미룬 다시 만들기를 지금 한다(self-test·시험 — 없으면 아무것도 하지 않는다).
    void FlushRebuild() noexcept;

    // key 행 이름 편집의 검사다(행 InlineEditableText — 거부면 error에 문구, 24.5절 세부 11).
    // 폴더는 폴더 이름 규칙이다(46.1절).
    bool ValidateName(uint64 key, StringView text, Text& error) noexcept;
    // 이름 편집 확정이다(행 — Rename 명령, 취소는 무시).
    void CommitRename(uint64 key, StringView text, ui::TextCommitReason reason) noexcept;
    // 고른 행 하나의 이름 편집을 연다(Rename 명령은 deferred — 다음 프레임). 하나가 아니면
    // 무시다.
    void BeginRename(uint32 user, bool deferred) noexcept;
    // 고른 Actor(컴포넌트)와 폴더를 지운다(Delete 명령 — 기록 하나, 폴더 안의 것은 남는다).
    // 레벨 스크립트가 가리키는 Actor가 있으면 먼저 묻는다(LevelDeletion).
    void DeleteSelection() noexcept;
    CommandResult DeleteSelected(const OutlinerEditTarget& target) noexcept;

    // 고른 것을 넣은 새 폴더를 만들고 그 행을 골라 이름 편집을 연다(46.5절 — 도구 줄 단추·문맥
    // 메뉴, UE SSceneOutliner::CreateFolder). 레벨이 없으면 Warning이다.
    void CreateFolder() noexcept;
    // 고른 폴더 하나 안에 빈 폴더를 만든다(이름 편집까지 — UE CreateSubFolder). 폴더 하나만 고른
    // 것이 아니면 아무것도 하지 않는다.
    void CreateSubfolder() noexcept;
    // 고른 Actor와 폴더를 복제하고 새것을 고른다(Duplicate 명령 — Docs/Design/RocksStrata/
    // 61-DuplicateCommand.ko.md 61.6절, 기록 하나). 폴더 안의 고르지 않은 것은 복제하지 않는다.
    void DuplicateSelection() noexcept;
    // 고른 폴더 하나를 안의 폴더와 Actor까지 모두 복제한다(검색에 빠진 것도 — UE Duplicate
    // Hierarchy). 폴더 하나만 고른 것이 아니면 아무것도 하지 않는다.
    void DuplicateFolderHierarchy() noexcept;
    // Create Folder 단추와 그 오른쪽 설정 단추다(self-test).
    ui::Button* CreateFolderButton() const noexcept;
    ui::MenuAnchor* SettingsButton() const noexcept;

    // folder가 새 Actor가 들어갈 현재 폴더인지다(행의 "(Current)" — 46.6절).
    bool IsCurrentFolder(const Guid& folder) const noexcept;
    // folder(영이면 없앤다)를 현재 폴더로 한다(문맥 메뉴 — 실패는 Warning).
    void SetCurrentFolder(const Guid& folder) noexcept;
    // 빈 폴더 감추기를 바꾸고 저장한다(설정 메뉴 — 저장하지 못하면 그대로다).
    void SetHideEmptyFolders(bool hide) noexcept;

    // 행 놓기 판정·놓기다(행이 부른다 — 판정 글은 끌기 장식).
    ui::DragOverReply DragOverRow(uint64 key, const ui::DragEvent& event) noexcept;
    bool DropOnRow(uint64 key, const ui::DragEvent& event) noexcept;
    // 행·빈 자리에서 끌기가 나갔다(장식 판정을 지운다).
    void LeaveDropTarget(const ui::DragEvent& event) noexcept;

    // key 행이 편집기에서 보이는지다(눈 칸 — 모르는 키는 참).
    bool IsRowVisible(uint64 key) const noexcept;
    // key 행에 눈을 그리는지다(Actor가 없는 폴더는 비운다 — 46.5절).
    bool HasRowEye(uint64 key) const noexcept;
    // 눈 칸 누름이다(OutlinerViewVisibility.cpp): key 행이 고른 것이면 고른 항목 모두, 아니면 그
    // 항목과 자손의 숨김을 뒤집고 칠하기를 연다. 참이면 칸이 capture를 쥐고 PaintVisibility·
    // EndVisibilityPaint를 부른다. 바꿀 Actor가 없거나(빈 레벨) 시작하지 못하면 거짓이다(실패는
    // Warning).
    bool BeginVisibilityPaint(uint64 key, Vec2 window) noexcept;
    // 앞 자리에서 window(창 좌표)까지 지나간 행에 같은 값을 칠한다(World 줄은 뺀다).
    void PaintVisibility(Vec2 window) noexcept;
    // 칠하기 기록을 닫는다(놓음·capture 잃음). 열린 칠하기가 없으면 아무것도 하지 않는다.
    void EndVisibilityPaint() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    // 트리 빈 자리 놓기(떼기 — 행이 받지 않은 끌기가 올라온다).
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    void OnWorldReleasing(EditorWorldSource& source) noexcept override;
    void OnWorldChanged(EditorWorldSource& source) noexcept override;
    void OnWorldAdvanced(EditorWorldSource& source, bool structureChanged) noexcept override;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    // 임시 숨김이 바뀌었다(명령·undo·redo — 눈 칸과 보임 정렬을 다시 맞춘다).
    void OnVisibilityChanged(const EditDocument& document) noexcept override;
    void OnActorListChanged(const EditDocument& document) noexcept override;
    // 현재 폴더가 바뀌었다(명령·undo·redo — 행의 표시를 다시 묶는다).
    void OnCurrentFolderChanged(const EditDocument& document) noexcept override;
    void OnSelectionChanged(const SelectionSet& selection,
                            const SelectionEvent& event) noexcept override;

    Result<void> BuildTopBar() noexcept;
    Result<void> BuildFooter() noexcept;
    Result<void> BuildHeader() noexcept;
    Result<void> BuildTree() noexcept;
    // 레벨이 없을 때의 자리(안내 글·New Level·Open Level 단추)를 만들어 붙인다(38장 세부 6 —
    // OutlinerViewEmpty.cpp).
    Result<void> BuildEmptyArea() noexcept;
    // 명령 id의 빈 화면 단추를 단추 줄에 더한다. 정의가 없으면 Error 뒤 빼고 Success다.
    Result<void> AddEmptyAction(Guid id) noexcept;
    // 빈 화면 간격을 테마 값으로 맞춘다(ApplyStyles).
    void ApplyEmptySpacing(float gap) noexcept;
    // 명령 목록이 있으면 단추 둘이 있는지 본다(SelfCheck).
    bool CheckEmptyArea() const noexcept;
    // 지금 레벨 문서(revision·선택)를 구독한다(앞 문서는 이미 닫혔다 — 풀지 않고 잊는다).
    void WatchDocument() noexcept;
    void StopWatchingDocument() noexcept;
    // 프레임 타이머를 건다(이미 있으면 그대로). 화면 트리에 붙지 않았으면 NotReady다.
    Result<void> StartFrameWork() noexcept;
    void RunFrameWork() noexcept;
    void ScheduleRebuild(bool levelChanged) noexcept;
    // 게임이 바뀐 것을 다음에 쉴 때 다시 만들게 한다(간격은 OnWorldAdvanced와 같다).
    void ScheduleGameRebuild() noexcept;
    // 접힌 줄을 기억한다(편집 World와 게임 World를 오갈 때 — 두 World의 짝은 키가 같다). 게임
    // World를 놓을 때는 거기 있던 줄만 고친다. 게임에 없던 줄은 편집 World에서 접힌 대로 남는다.
    void RememberCollapsed() noexcept;
    // 모두 펼친 뒤 기억한 줄을 다시 접는다.
    void RestoreCollapsed() noexcept;
    void Rebuild() noexcept;
    void ApplyFilter(StringView query) noexcept;
    void ApplySort(usize column, ui::ColumnSortMode mode) noexcept;
    // 보임 정렬이면 지금 숨김으로 다시 정렬한다.
    void ResortByVisibility() noexcept;
    // key 행(World 줄이면 모든 뿌리)과 자손의 Actor를 out 뒤에 더한다.
    Result<void> AppendRowActors(uint64 key, Array<ObjectHandle>& out) const noexcept;
    // 열린 칠하기 안에서 actors에 그 값을 쓴다(실패는 Warning).
    void ApplyVisibilityPaint(Span<const ObjectHandle> actors) noexcept;
    void UpdateFooter() noexcept;
    void ShowLevel(bool open) noexcept;

    // 레벨 세션의 명령 대상이다(열린 레벨이 없으면 IsValid 거짓).
    OutlinerEditTarget Target() const noexcept;
    // 트리에서 고른 Actor들이다(선택 순서 — 레벨 스크립트는 빠진다). 할당 실패면 거짓(Warning).
    bool SelectedActors(Array<ObjectHandle>& out) const noexcept;
    // 문서 선택에 넣을 것이다: 트리에서 고른 Actor와 레벨 스크립트(선택 순서). 할당 실패면
    // 거짓(Warning).
    bool SelectedObjects(Array<ObjectHandle>& out) const noexcept;
    // 트리에서 고른 폴더들이다(선택 순서 — 폴더 고름은 트리에만 있다). 할당 실패면 거짓(Warning).
    bool SelectedFolders(Array<Guid>& out) const noexcept;
    // 폴더 명령(Create Folder·Move To)의 대상이다: 문서에서 고른 레벨 Actor(접힌 부모 아래라 행이
    // 없는 것도 — 메뉴의 다른 명령과 같다)와 트리에서 고른 폴더. 할당 실패면 거짓(Warning).
    bool FolderCommandItems(Array<ObjectHandle>& actors, Array<Guid>& folders) const noexcept;
    // 트리에서 고른 폴더가 있는지, 폴더 하나만 골랐으면 그 항목 번호(아니면 OutlinerNoItem)다.
    bool HasSelectedFolder() const noexcept;
    uint32 OnlySelectedFolder() const noexcept;
    // 레벨 스크립트 항목이다(Docs/Design/LevelScript 11.10절 — OutlinerViewLevelScript.cpp): 고른
    // 것에 들어 있는지, 그것만 골랐는지, 문맥 메뉴의 제거 항목과 그 동작(실패는 Warning).
    bool HasSelectedLevelScript() const noexcept;
    // 트리에서 레벨 스크립트의 줄만 고름을 푼다. 문서의 선택은 부르는 쪽이 맞춘다.
    void DeselectLevelScript() noexcept;
    bool IsOnlyLevelScriptSelected() const noexcept;
    void FillLevelScriptSection(ui::MenuBuilder& menu) noexcept;
    bool CanEditLevelScript() const noexcept;
    // 레벨 스크립트의 파일을 외부 편집기로 연다.
    void EditLevelScript() noexcept;
    bool CanRemoveLevelScript() const noexcept;
    void RemoveLevelScript() noexcept;
    // actor를 레벨 스크립트에 넣는 항목 둘이다.
    void FillLevelScriptActor(ui::MenuBuilder& menu, ObjectHandle actor) noexcept;
    Result<void> FillLevelScriptEvents(ui::MenuBuilder& menu, ObjectHandle actor) noexcept;
    // 문서 선택 중 트리에 보이는 항목의 키다. 할당 실패면 거짓(Warning).
    bool DocumentSelectionKeys(Array<uint64>& out) const noexcept;
    // 트리 선택이 바뀌었다. 사용자 선택(Pointer·Navigation·Key)만 문서 선택 명령으로 보낸다.
    void OnTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    // 트리에서 고른 World 줄·폴더를 ownSelection_에 기억한다. 할당 실패면 Warning 뒤 남은 것만이다.
    void RememberOwnSelection() noexcept;
    // 트리 선택을 문서 선택에 맞춘다(되부름 막는 마커 안에서).
    void SyncTreeSelection() noexcept;
    // 문서에서 고른 Actor를 out에 쓴다(문서가 없으면 비운다). 읽지 못하면 거짓이다(Warning).
    bool DocumentActors(Array<ObjectHandle>& out) const noexcept;
    // 지금 문서에서 고른 Actor를 트리가 맞춘 것으로 기억한다.
    void RememberSyncedActors() noexcept;
    // 문서에서 고른 Actor가 기억한 것 그대로인지다.
    bool IsDocumentSelectionSynced() const noexcept;
    // 트리에서 key 행만 고르고 문서 선택 명령을 한 번 보낸다(오른쪽 누름 — Select 기록 하나).
    void SelectOnlyRow(uint64 key) noexcept;
    void RevealKey(uint64 key) noexcept;
    // 문서 선택 중 마지막으로 고른 보이는 항목을 보이게 굴린다(밖에서 바뀐 선택 — 36.3절 17).
    void RevealLastSelected() noexcept;
    // 밖에서 바뀐 선택 보이기 일이 걸려 있으면 한다(프레임 일·FlushRebuild).
    void RunSelectionReveal() noexcept;
    // 끌어 놓기 부착 뒤 새 부모 펼치기·옮긴 항목 보이기가 걸려 있으면 한다(다시 만든 뒤 — 프레임
    // 일·FlushRebuild, UE SSceneOutliner Moved 처리 SetItemExpansion).
    void RunPendingExpand() noexcept;
    // 걸려 있는 새 부모 펼치기를 지금 한다(다시 만들기가 선택을 맞추기 전에도 부른다 — 접힌 폴더로
    // 옮긴 폴더의 고름이 남게).
    void ExpandPendingParent() noexcept;
    // index 항목의 접힌 조상(World 줄까지)을 펼친다. 펼친 것이 있으면 참이다(실패는 Warning).
    bool ExpandAncestors(uint32 index) noexcept;
    // self-check: Add 메뉴 Recent에 놓은 Point Light 행이 있는지다(36장 36.4절).
    bool CheckRecentPlaced() noexcept;
    OutlinerRow* RowFor(uint64 key) const noexcept;
    uint64 RowKeyAt(Vec2 window) const noexcept;

    // 고른 행들(Actor·폴더)의 끌기를 시작한다.
    ui::PointerReply BeginRowDrag(uint64 key, const ui::PointerEvent& event) noexcept;
    bool IsOverTree(const ui::DragEvent& event) const noexcept;
    ui::DragOverReply DragOverArea(const ui::DragEvent& event) noexcept;

    // 범위 명령 목록을 만들어 Rename·Delete를 매핑한다(Initialize — 26.5절 4).
    Result<void> BuildCommands() noexcept;
    // LevelEditor 셋의 목록을 만들어 선택·보이기 명령을 매핑한다(36장 36.3절 18 — 셋이 없으면
    // Warning 뒤 목록 없이 간다).
    Result<void> BuildLevelCommands() noexcept;
    // Tryout이 도는 동안 chord가 Strata.PlayWorld 셋에 묶여 있으면 참이다(레벨 목록이 그 키를 창
    // 목록에 넘긴다 — UE PlayWorld 목록 먼저, 36장 36.3절 18).
    bool YieldsToTryout(const ui::KeyChord& chord) const noexcept;
    // 명령을 부른 사용자다(Application::LastInputUser — 화면 트리 밖이면 0).
    uint32 CommandUser() const noexcept;
    Result<void> OpenContextMenu(Vec2 local, uint32 user) noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    bool CanStep(bool undo) const noexcept;
    void Step(bool undo) noexcept;

    // Actor Options 묶음이다(36장 36.3절 19 — OutlinerViewActorOptions.cpp). 대상은 문서 선택
    // 가운데 대상 레벨 Actor다(LevelActorSelection — 할당 실패면 거짓, Warning).
    bool LevelActorSelection(Array<ObjectHandle>& out) const noexcept;
    void FillActorOptions(ui::MenuBuilder& menu) noexcept;
    // Visibility 하위 메뉴다(44.4.2절 5 — UE FillElementVisibilityMenu: Selection·World 두 묶음).
    Result<void> FillVisibility(ui::MenuBuilder& menu) noexcept;
    // Attach To 하위 메뉴다("None" 행·Actor 선택기). 고른 레벨 Actor가 없으면 NotFound다.
    Result<void> FillAttachTo(ui::MenuBuilder& menu) noexcept;
    // Detach 명령이다(고른 것 가운데 붙은 것이 있을 때 켜짐 — 실패는 Warning).
    bool CanDetach() const noexcept;
    void DetachSelection() noexcept;
    // 선택기에서 고른 parent에 고른 Actor들을 붙인다(메뉴 전체를 닫은 뒤 — 실패는 Warning).
    void AttachSelectionTo(ObjectHandle parent) noexcept;

    // Asset Options 묶음이다(36장 36.3절 20 — OutlinerViewAssetOptions.cpp). 참조는 고른 레벨
    // Actor가 참조하는 에셋 가운데 색인에 있는 것이다(IndexedReferences — 재료가 없으면 Warning
    // 한 번, 모으기·할당 실패면 Warning, 둘 다 거짓·빈 out).
    bool IndexedReferences(Array<AssetId>& out) const noexcept;
    void FillAssetOptions(ui::MenuBuilder& menu) noexcept;
    // Browse to Asset(s)다(참조와 셸 브라우징이 있을 때 켜짐 — 실패는 Warning).
    bool CanBrowseToAssets() const noexcept;
    void BrowseToAssets() noexcept;
    // Edit다(열 수 있는 참조가 있을 때 켜짐). confirm이면 여럿일 때 먼저 묻는다(Ctrl+E — UE
    // bConfirmMultiple).
    bool CanEditAssets() const noexcept;
    void EditAssets(bool confirm) noexcept;
    // assets를 차례로 연다(열 수 없는 종류는 Info, 실패는 Warning).
    void OpenAssets(Span<const AssetId> assets) noexcept;
    // 여럿 열기 확인 대화상자를 연다(앞 것은 닫는다 — 실패는 Warning).
    void ConfirmEditAssets() noexcept;
    void HandleEditConfirmed(bool yes) noexcept;
    // 열린 확인 대화상자를 닫는다(대답 없이 — 소멸자·새 물음).
    void CloseEditConfirm() noexcept;

    // World 줄이다(41장 41.4절 — OutlinerViewWorld.cpp). 트리 선택이 World 줄 하나인지다(문맥
    // 메뉴 Hierarchy 묶음).
    bool IsOnlyWorldSelected() const noexcept;
    // Hierarchy 묶음을 채운다(UE FillDefaultContextBaseMenu — World 줄 항목, Create Folder·Create
    // Subfolder, 폴더만 골랐으면 Select, 고른 것이 있으면 Move To — OutlinerViewFolders.cpp).
    void FillHierarchySection(ui::MenuBuilder& menu) noexcept;
    // 문맥 메뉴 "Outliner" 묶음이다: Move To, 폴더만 골랐으면 Edit.
    void FillItemsSection(ui::MenuBuilder& menu) noexcept;
    // Duplicate·Delete·Rename의 Edit 하위 메뉴를 더한다. 명령 목록이 없으면 더하지 않는다.
    void AddEditMenu(ui::MenuBuilder& menu) noexcept;
    Result<void> FillFolderSelect(ui::MenuBuilder& menu) noexcept;
    Result<void> FillMoveTo(ui::MenuBuilder& menu) noexcept;
    // 고른 폴더 안의 Actor를 고른다(폴더 고름은 풀린다 — 없으면 거짓).
    bool FolderContents(bool descendants, Array<ObjectHandle>& out) const noexcept;
    void SelectFolderContents(bool descendants) noexcept;
    // 고른 것을 folder(영이면 맨 위)로 옮긴다(Move To — 메뉴 전체를 닫은 뒤).
    void MoveSelectionTo(const Guid& folder) noexcept;
    // actors·folders를 옮기고, 성공하면 새 부모를 펼치고 첫 항목을 보인다(끌어 놓기·Move To).
    void MoveItems(const Guid& folder, Span<const ObjectHandle> actors,
                   Span<const Guid> folders) noexcept;
    // 만든 폴더를 다시 만든 뒤 고르고 이름 편집을 연다(명령 결과를 받는다 — 실패는 Warning).
    void ShowCreatedFolder(const CommandResult& result, const Guid& created) noexcept;
    // 만든 폴더 고르기·이름 편집이 걸려 있으면 한다(다시 만든 뒤 — 프레임 일·FlushRebuild).
    void RunPendingFolder() noexcept;
    // Duplicate를 실행할 수 있는 상태인지다(Actor나 폴더를 골랐고 레벨 스크립트·컴포넌트는 고르지
    // 않았다 — OutlinerViewDuplicate.cpp).
    bool CanDuplicateSelection() const noexcept;
    // folders와 actors를 title 기록 하나로 복제하고 거부를 알린다.
    void DuplicateItems(Span<const Guid> folders, Span<const ObjectHandle> actors,
                        StringView title) noexcept;
    // 복제한 폴더 고르기가 걸려 있으면 한다(다시 만든 뒤 — 프레임 일·FlushRebuild). 사본의 줄은
    // 고른 채로 둔다. 이름 편집은 열지 않는다. 검색에 빠진 폴더는 고르지 않는다.
    void RunPendingDuplicates() noexcept;
    // 검색을 지운 뒤에도 index 항목과 그 조상이 펼쳐져 있게 기억한다(검색 중이 아니면 아무것도 하지
    // 않는다).
    void ExpandAfterFilter(uint32 index) noexcept;
    // 도구 줄의 Create Folder 단추를 만든다.
    Result<SharedPtr<ui::Button>> MakeCreateFolderButton() noexcept;
    // 도구 줄의 설정 단추와 그 메뉴다(46.6절 — OutlinerViewSettings.cpp).
    Result<SharedPtr<ui::MenuAnchor>> MakeSettingsButton() noexcept;
    Result<SharedPtr<ui::Element>> MakeSettingsMenu() noexcept;
    // 설정 메뉴의 Worlds 묶음이다(54.4절 — worldView_가 있을 때만).
    void FillWorldChoices(ui::MenuBuilder& menu) noexcept;
    // 사용자 설정을 붙이고 모델에 준다(Initialize).
    void AttachPreferences() noexcept;
    // Current Folder 묶음을 채운다(Make·Clear Current Folder).
    void FillCurrentFolder(ui::MenuBuilder& menu) noexcept;
    // 끄는 것을 접힌 folder 행 위에 잠시 두면 펼친다(folder가 폴더가 아니면 예약을 푼다).
    void WatchHoverExpand(uint32 folder) noexcept;
    void RunHoverExpand() noexcept;

    // World 묶음을 채운다(World 줄 하나를 골랐을 때만 — Browse to Asset·World Settings).
    void FillWorldSection(ui::MenuBuilder& menu) noexcept;
    // 레벨 에셋을 브라우저에서 보인다(브라우징이 있고 레벨이 색인에 있을 때 켜짐 — 실패는 Warning).
    bool CanBrowseToWorld() const noexcept;
    void BrowseToWorld() noexcept;
    // World Settings 패널을 연다(셸 확장 — 실패는 Warning).
    void OpenWorldSettings() noexcept;
    // 트리 행 두 번 누르기다(World 줄이면 World Settings, 폴더면 펼치고 접기, Actor면 viewport
    // 초점).
    void OnItemDoubleClicked(uint64 key) noexcept;
    // 끄는 것이 모두 Actor가 정한 부모 아래에 있고 붙어 있지 않으면(지형 region 등) 첫 항목이다.
    // 폴더나 맨 위로 옮겨도 그 자리에 그대로 보인다. 아니면 OutlinerNoItem이다.
    uint32 StayingItem(World& world, const OutlinerDragOperation& operation) const noexcept;
    // folder(영이면 맨 위 — 트리 빈 자리·World 줄)로 옮기기 판정이다(장식 글을 정한다).
    ui::DragOverReply MoveVerdict(OutlinerDragOperation& operation, const Guid& folder) noexcept;
    // World 줄 이름이다: 게임 World면 그 이름, 아니면 지금 레벨 경로의 마지막 이름(경로를 못 읽으면
    // Warning 뒤 경로 전체).
    void LevelName(String& out) const noexcept;
    // 편집 레벨의 이름이다(지금 보이는 World와 무관).
    void EditLevelName(String& out) const noexcept;
    // World 줄 self-test다(41.4절 8 — OutlinerViewWorldSelfTest.cpp). parent에 child가 붙은 열린
    // 레벨(저장됨)에서 부르고 끝나면 같은 부착이다.
    bool CheckWorldRow(ObjectHandle parent, ObjectHandle child,
                       const PanelSelfCheckContext& context) noexcept;

    // 레벨 스크립트 줄 self-test다(LevelScript 11.10절 — OutlinerViewLevelScriptSelfTest.cpp).
    // parent에 child가 붙은 열린 레벨에서 부른다. 끝나면 레벨 스크립트가 없고 child 하나를 고른
    // 상태다.
    bool CheckLevelScriptRow(ObjectHandle parent, ObjectHandle child,
                             const PanelSelfCheckContext& context) noexcept;
    // Sparks로 쓴 레벨 스크립트의 self-test다(LevelScript 11.10절 "창 검사" —
    // OutlinerViewSparksLevelScriptSelfTest.cpp). self-test가 Sparks 프로그램을 실었을 때만 부른다.
    // child가 있고 레벨 스크립트가 없는 열린 레벨에서 부르고, 끝나면 같은 상태로 child를 고른다.
    bool CheckSparksLevelScript(ObjectHandle child, const PanelSelfCheckContext& context) noexcept;

    // STD70 레벨 흐름 self-test다(self-test 프로젝트에서만 — OutlinerViewSelfTest.cpp). context의
    // capture로 메뉴 화면을 남긴다.
    bool CheckLevelFlow(const PanelSelfCheckContext& context) noexcept;
    // 문맥 메뉴 등록부 검사다(25장 25.6절 — OutlinerViewMenuSelfTest.cpp).
    bool CheckContextMenu() noexcept;
    // 선택 명령 검사다(36장 36.4절 PA4a — OutlinerViewSelectSelfTest.cpp). parent에 child가 붙은
    // 열린 레벨에서 부르고, 끝나면 child 하나를 고른 상태로 둔다.
    bool CheckSelectCommands(ObjectHandle parent, ObjectHandle child) noexcept;
    // Actor Options 검사다(36장 36.4절 PA4b — OutlinerViewActorOptionsSelfTest.cpp). parent에
    // child가 붙은 열린 레벨에서 부르고(context.capture로 하위 메뉴 화면을 남긴다), 끝나면 같은
    // 부착·child 하나를 고른 상태로 둔다.
    bool CheckActorOptions(ObjectHandle parent, ObjectHandle child,
                           const PanelSelfCheckContext& context) noexcept;
    // Asset Options 검사다(36장 36.4절 PA4c — OutlinerViewAssetOptionsSelfTest.cpp). 참조가 없는
    // child를 고른 열린 레벨에서 부르고, 끝나면 놓은 Actor를 되돌려 child 하나를 고른 상태로 둔다.
    bool CheckAssetOptions(ObjectHandle child, const PanelSelfCheckContext& context) noexcept;
    // 보이기 눈 검사다(44.4.2절 4 — OutlinerViewVisibilitySelfTest.cpp). parent에 child가 붙은 열린
    // 레벨에서 부르고, 끝나면 모두 보이고 child 하나를 고른 상태로 둔다.
    bool CheckVisibility(ObjectHandle parent, ObjectHandle child,
                         const PanelSelfCheckContext& context) noexcept;
    // Actor 폴더 검사다(46.7절 — OutlinerViewFoldersSelfTest.cpp). parent에 child가 붙은 열린
    // 레벨에서 부르고, 끝나면 폴더가 없고 같은 부착에 child 하나를 고른 상태로 둔다.
    bool CheckFolders(ObjectHandle parent, ObjectHandle child,
                      const PanelSelfCheckContext& context) noexcept;
    // Duplicate 단축키와 거부 알림 검사다(61.8절 — OutlinerViewDuplicateSelfTest.cpp). parent에
    // child가 붙어 있고 child 하나를 고른 레벨에서 부르고, 같은 상태로 둔다.
    bool CheckDuplicateCommand(ObjectHandle parent, ObjectHandle child,
                               const PanelSelfCheckContext& context) noexcept;
    // 폴더 복제 검사다(61.8절 — OutlinerViewDuplicateSelfTest.cpp). outer 안에 parent와 폴더
    // inner가 있고 inner 안에 child가 있는 레벨에서 부른다. 끝나면 폴더와 Actor는 그대로이고
    // child 하나를 고른 상태다.
    bool CheckFolderDuplicate(const Guid& outer, const Guid& inner, ObjectHandle parent,
                              ObjectHandle child, const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    EditorLevelSession& session_;
    EditorWorldSource& worldSource_;
    EditorWorldView* worldView_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    OutlinerModel model_;
    SharedPtr<OutlinerRowSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::Button> createFolder_;
    SharedPtr<ui::MenuAnchor> settings_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::TextLabel> footer_;
    SharedPtr<ui::TextLabel> empty_;
    // 보기 사용자 설정이다.
    OutlinerPreferences preferences_;
    // 레벨이 없을 때 가운데에 보이는 자리다(안내 글 + 단추 줄).
    SharedPtr<ui::VerticalStack> emptyArea_;
    SharedPtr<ui::WrapStack> emptyRow_;
    SharedPtr<const ui::CommandList> mainFrameCommands_;
    // 문맥 메뉴 채우기 문맥에 넣는 레벨 편집 메뉴 문맥이다.
    LevelEditorMenuContext menuContext_{};
    Array<SharedPtr<ui::Button>> emptyButtons_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    // 여럿 열기 확인 대화상자다(열려 있을 때만 — self-check가 대답한다).
    SharedPtr<ui::MessageDialog> editConfirm_;
    // 확인 대화상자 콜백의 수명 마커다(소멸자가 먼저 놓아 닫힘 처리가 이 본체를 부르지 않게 한다).
    struct EditConfirmToken {};
    SharedPtr<EditConfirmToken> editConfirmToken_;
    MenuRegistry* menus_ = nullptr;
    EditorCommands* shellCommands_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    ShellExtensions* extensions_ = nullptr;
    LevelViewportTracker* viewports_ = nullptr;
    EditorModeManager* modes_ = nullptr;
    LevelScriptOpener* levelScripts_ = nullptr;
    LevelScriptReferences* levelScriptReferences_ = nullptr;
    // 마지막으로 연 Add Level Script Event 하위 메뉴의 이벤트다.
    Array<LevelScriptActorEvent> levelScriptEvents_;
    // 행의 클래스 아이콘이다(TypeId마다 기억한다 — ClassIcon).
    ClassIconCache classIcons_;
    // Generic 편집 명령을 모드에 먼저 묻는다(commands_가 가리킨다).
    LevelEditCommands edits_;
    LevelDeletion deletion_;
    SharedPtr<ui::CommandList> commands_;
    // LevelEditor 셋 목록이다(선택 단축키 — 없을 수 있다).
    SharedPtr<ui::CommandList> levelCommands_;
    // 트리 빈 자리 놓기 표시다(행 위로 가면 지운다 — 활성 강조는 하나).
    EditorDropHint areaHint_;
    // 구독 중인 레벨 문서다(레벨이 없으면 null).
    EditDocument* document_ = nullptr;
    // 트리를 마지막으로 맞춘 문서 선택의 Actor다. 이것이 그대로면 트리에만 있는 고름(World
    // 줄·폴더)이 남는다.
    Array<ObjectHandle> syncedActors_;
    // 트리에만 있는 고름(World 줄·폴더의 키)이다. 접히거나 검색에 걸러져 행이 없어도 기억했다가
    // 다시 보이면 고른다(46.5절).
    Array<uint64> ownSelection_;
    // 편집 World와 게임 World에서 접은 줄이다. 다른 레벨을 열면 비운다.
    HashSet<uint64> collapsed_;
    // 거르기 전 펼침 상태다(검색을 지우면 되돌린다).
    Array<uint64> expandedBeforeFilter_;
    // 미룬 일(다시 만들기·보이기·이름 편집 열기)의 프레임 타이머다(할 일이 없으면 놓는다).
    SharedPtr<ui::UiTimer> frameTimer_;
    // 다음 프레임에 보이게 할 항목·이름 편집을 열 항목이다.
    Optional<uint64> pendingReveal_;
    // 열린 눈 칠하기다(누름에서 놓음까지).
    Optional<OutlinerVisibilityPaint> paint_;
    // 다음 다시 만들기 뒤 펼칠 새 부모 항목이다(끌어 놓기 부착 — 24.5절 세부 11).
    Optional<uint64> pendingExpand_;
    Optional<uint64> pendingRename_;
    // 다음 다시 만들기 뒤 고르고 이름 편집을 열 새 폴더다.
    Optional<Guid> pendingFolder_;
    // 다음 다시 만들기 뒤 사본과 함께 고를 새 폴더다.
    Array<Guid> pendingDuplicates_;
    // 끄는 것이 머무는 접힌 폴더와 펼칠 때까지의 타이머다.
    Optional<uint64> hoverExpand_;
    SharedPtr<ui::UiTimer> hoverTimer_;
    uint32 pendingRenameUser_ = 0;
    uint32 pendingRenameFrames_ = 0;
    uint64 requestId_ = 0;
    OutlinerActorCounts footerCounts_{};
    uint32 footerSelected_ = 0;
    bool rebuildPending_ = false;
    // 게임 도중 Actor가 생기거나 없어졌다. 이 시각(platform::MonotonicTicks)이 지나면 다시 만든다.
    bool gameRebuildPending_ = false;
    uint64 nextGameRebuild_ = 0;
    // 앞 World를 놓을 때 게임 World를 보이고 있었는지다.
    bool releasedTryout_ = false;
    // 다음 다시 만들기가 편집 World와 게임 World를 오가거나 게임이 맵을 옮긴 것인지다.
    bool worldSwitched_ = false;
    // 칠하는 동안 숨김이 바뀌어 놓을 때 보임 정렬을 다시 한다.
    bool visibilitySortPending_ = false;
    // 미룬 다시 만들기에 레벨 바뀜이 들었는지다(그러면 모두 펼친다 — UE 처음 펼침).
    bool levelChangedPending_ = false;
    // 트리 선택을 문서에 맞추는 중이다(트리 선택 알림을 Select로 되돌려 보내지 않는다).
    bool syncingSelection_ = false;
    // 트리 선택을 문서 선택 명령으로 보내는 중이다(그 알림은 밖에서 바뀐 선택이 아니다).
    bool applyingSelection_ = false;
    // 다음 프레임 일로 마지막 고른 항목을 보이게 굴린다(밖에서 바뀐 선택).
    bool revealSelectionPending_ = false;
    bool watchingSelection_ = false;
    // Asset Options 재료(에셋 세션·브라우징·종류 등록부)가 없다는 Warning을 남겼다.
    mutable bool assetServicesWarned_ = false;
    // 참조 모으기 실패를 알린 문서 revision이다(같은 실패를 메뉴마다 되풀이하지 않는다).
    mutable bool referencesFailureWarned_ = false;
    mutable uint64 referencesFailureRevision_ = 0;
    bool listening_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
