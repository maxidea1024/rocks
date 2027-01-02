#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class DockManager;
class Element;
class FontText;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class AssetEditorWindow;
class AssetWindowReimport;
class EditorCommands;
class GraphCommands;
class GraphEditing;
class MenuRegistry;
class PreviewWorldHost;
class ShellAppliedEdits;
class ShellAssetEvents;
class ShellHostProfile;
class ShellSceneRendering;
class ShellTexturePreview;

// 미리보기 viewport 재료다(Docs/Design/RocksStrata 48.4절). 셸 밖(시험)이면 모두 null일 수 있고,
// 그때 편집기는 안내 글을 보인다. 모두 내용의 release보다 오래 산다.
struct AssetEditorPreviewArgs {
    // 미리보기 World를 만드는 서비스다.
    PreviewWorldHost* worlds = nullptr;
    // 장면을 그리는 셸 서비스다.
    ShellSceneRendering* scenes = nullptr;
    // 텍스처를 렌더 타깃에 그리는 셸 서비스다(Docs/Design/TextureEditor.ko.md 7.2절).
    ShellTexturePreview* textures = nullptr;
    // 편집기가 계산한 화소를 텍스처로 올려 그릴 때 쓴다(소리의 Spectrogram 등). 만든 텍스처는
    // 내용의 release가 놓는다.
    ui::UiRenderer* renderer = nullptr;
    // 셸이 글자를 그리는 곳이다. 저장하지 않은 글꼴로 글자를 그리는 편집기가 UiFontSource를 붙인다
    // (Docs/Design/Font 17.9절). 붙인 소스는 내용의 release가 뗀다.
    ui::FontText* text = nullptr;
    // 셸 명령·메뉴 등록부다(viewport 단축키와 툴바).
    EditorCommands* commands = nullptr;
    MenuRegistry* menus = nullptr;
    // 사용자 설정이다(AssetPreviewSettings).
    config::ConfigContext* settings = nullptr;
};

// 에셋 편집기 메뉴·툴바 이름이다(Docs/Design/RocksStrata 25장 25.5절 9·MaterialEditor 5.7절 —
// UE 에셋 편집기 메뉴). 셸 host가 공통 부모를 등록하고, 편집기마다 `AssetEditor.<name>.MainMenu`·
// 그 하위 메뉴 `AssetEditor.<name>.MainMenu.<항목>`·툴바 `AssetEditor.<name>.ToolBar`를 등록한다.
// 편집기 모듈은 공장 인자의 메뉴 이름(AssetEditorArgs::mainMenu·toolBar)과 아래 항목 이름으로
// 묶음을 더한다(등록 전 이름도 받는다 — 25장 STD74).
inline constexpr StringView AssetEditorMainMenuName = "AssetEditor.MainMenu";
inline constexpr StringView AssetEditorDefaultToolBarName = "AssetEditor.DefaultToolBar";
// 툴바 공통 묶음이다(UE AssetEditorToolkit.cpp 1428행 "CommonActions" — Save·Browse).
inline constexpr StringView AssetEditorCommonActionsSection = "CommonActions";
// 막대 항목(하위 메뉴) 이름이다 — 하위 메뉴 이름은 `<막대 메뉴>.<항목>`이다.
inline constexpr StringView AssetEditorFileEntry = "File";
inline constexpr StringView AssetEditorEditEntry = "Edit";
inline constexpr StringView AssetEditorAssetEntry = "Asset";
inline constexpr StringView AssetEditorWindowEntry = "Window";
inline constexpr StringView AssetEditorToolsEntry = "Tools";
inline constexpr StringView AssetEditorHelpEntry = "Help";
// 공통 하위 메뉴다(편집기 하위 메뉴의 부모).
inline constexpr StringView AssetEditorFileMenuName = "AssetEditor.MainMenu.File";
inline constexpr StringView AssetEditorEditMenuName = "AssetEditor.MainMenu.Edit";
inline constexpr StringView AssetEditorAssetMenuName = "AssetEditor.MainMenu.Asset";
inline constexpr StringView AssetEditorWindowMenuName = "AssetEditor.MainMenu.Window";
inline constexpr StringView AssetEditorToolsMenuName = "AssetEditor.MainMenu.Tools";
inline constexpr StringView AssetEditorHelpMenuName = "AssetEditor.MainMenu.Help";
// 공통 묶음이다(File "Save" — Save·Save All·Choose Files to Save, Edit "History" — Undo·Redo, Asset
// "Actions" — Find in Asset Browser·Reimport). Edit에는 설정 묶음 ShellEditConfigurationSection도
// 있다.
inline constexpr StringView AssetEditorFileSection = "FileSave";
inline constexpr StringView AssetEditorEditHistorySection = "EditHistory";
inline constexpr StringView AssetEditorAssetSection = "AssetEditorActions";
// 기본 공장 편집기 이름이다(예약 — 등록할 수 없다).
inline constexpr StringView GenericAssetEditorName = "GenericAssetEditor";
// 편집기 이름 최대 바이트다(영문자·숫자만 — 배치 파일 이름 `AssetEditor-<name>`이 LayoutFile 이름
// 한도 64바이트 안에 들게, MaterialEditor 5.7절 ME1b3 세부 11).
inline constexpr usize AssetEditorNameMaxBytes = 52;
// Window 메뉴의 편집기 탭 묶음이다(동적 — 창 docks의 listed 탭, ME1b3 세부 8).
inline constexpr StringView AssetEditorTabsSection = "AssetEditorTabs";

// 에셋 편집기 창 내용을 만들 재료다(MaterialEditor 5.7절 `AssetEditorArgs`). details는 일반 에셋
// 창과 같은 재료(문서·편집 명령·대표 객체·에셋 세션·찾아가기·종류 등록부·셰이퍼)다. graphs·
// graphCommands는 셸 그래프 편집 기반(없으면 null — 5.6절), bindings는 편집기가 자기 명령 셋으로 창
// 명령 목록을 만들 바인딩 관리자다. mainMenu·toolBar는 이 편집기 메뉴 이름, window는 창 서비스,
// reimport는 이 에셋의 재임포트다(Docs/Design/MeshEditor 10.13절). assetEvents는 에셋 색인이
// 바뀌었다는 셸 알림이다(없으면 null) — 내용이 구독하면 release에서 푼다.
// appliedEdits는 적용해야 레벨에 보이는 편집기가 에셋을 붙잡는 서비스다(Docs/Design/MaterialEditor
// 12.4절 — 없으면 null, 그때 고친 내용은 다른 에셋처럼 바로 보인다).
// hostProfile은 쿠킹과 같은 셰이더 형식을 고를 때 읽는 호스트 프로필이다(없으면 null — 시험).
// preview는 미리보기 viewport 재료다. 모두 내용의 release까지 산다.
struct AssetEditorArgs {
    AssetDetailsArgs details{};
    GraphEditing* graphs = nullptr;
    GraphCommands* graphCommands = nullptr;
    const ui::BindingManager* bindings = nullptr;
    StringView mainMenu{};
    StringView toolBar{};
    AssetEditorWindow* window = nullptr;
    AssetWindowReimport* reimport = nullptr;
    ShellAssetEvents* assetEvents = nullptr;
    ShellHostProfile* hostProfile = nullptr;
    ShellAppliedEdits* appliedEdits = nullptr;
    AssetEditorPreviewArgs preview{};
};

// 닫기·저장 물음의 답이다(참이면 닫거나 저장해도 된다). 내용이 답이 정해졌을 때 한 번 부른다.
using AssetEditorCloseReply = Delegate<void(bool)>;

// 공장이 만든 창 내용이다. element는 창 틀의 내용 칸에 들어간다(창이 쥐므로 문서보다 오래 살 수
// 있다). commands는 공장이 만든 창 명령 목록이다(없어도 된다 — host가 그 창 Application·메뉴·툴바
// 채우기 문맥에 단다). docks는 내용 안 독 영역이다(없으면 null — ME1b3 탭 목록·배치). 셸은 그 탭을
// 창 밖에 띄울 수 있게 하므로, 탭을 보이거나 보이는지 묻는 편집기 코드는 InvokeTab·IsActiveInGroup
// 등을 쓴다(UiToolkit 33.24절). release는
// host가 문서를 닫기 전에 한 번 부른다(창 닫기·패키지 닫기·편집기 등록 놓기·셸 끝 — 그 뒤 내용은
// 문서·명령·객체를 쓰지 않는다). release 때 host는 commands를 창 Application에서 떼지만(단축키),
// 창이 닫히는 다음 Step까지 메뉴 막대 문맥에는 남는다 — 모듈은 release 뒤 명령의 canExecute를
// 거짓으로 둔다. lease는 공장이 아니라 ShellExtensions::MakeAssetEditor가 채운다(등록 lease 사본 —
// 창이 내용을 놓을 때까지 내용 코드를 보존한다). lease는 마지막 멤버라 가장 먼저 부서지지만 계수만
// 줄이고 코드는 host가 창이 부서진 뒤 놓는다(retired lease).
//
// elementCommands는 내용 안 요소의 명령 목록이다(없어도 된다 — 예: 그래프 캔버스 GraphEditor 목록,
// MaterialEditor 5.8절 ME1c2 세부 4). host는 메뉴 막대·툴바 채우기 문맥에만 commands 뒤에 달고 창
// Application에는 달지 않는다(단축키는 그 요소가 키 초점일 때 요소가 처리한다 — 창에도 달면 같은
// 키가 두 번 처리된다). release 뒤 그 명령의 canExecute도 거짓이어야 한다.
//
// hasUnapplied·confirmClose는 닫기 전에 묻는 연결점이다(Docs/Design/RocksStrata 33.15절 — UE
// FAssetEditorToolkit::OnRequestClose). 적용하지 않은 값을 쥐는 편집기만 준다(둘 다 비거나 둘 다
// 있어야 한다 — 하나만이면 창 열기가 InvalidArgument).
// - hasUnapplied: 적용하지 않은 값이 있나. 아무것도 바꾸지 않는다. host는 부르기 전에 그 창의
//   초점을 비워 치던 칸을 확정한다.
// - confirmClose: 물음을 열고 답을 reply로 돌려준다. 물을 것이 없어졌으면 바로 참을 불러도 된다.
//   실패를 돌려주면 reply를 부르지 않는다(host는 닫지 않는다). 참을 답할 때는 사용자가 되살릴
//   수 있는 방법(실행 취소)으로만 값을 버린다 — 끝내기는 뒤의 저장 물음에서 취소될 수 있고, 창이
//   정말 닫히면 release가 온다.
// - release 뒤에는 열린 물음을 닫고 reply를 부르지 않는다.
//
// confirmSave는 이 창의 Save 전에 묻는다(없어도 된다). 답과 실패의 규칙은 confirmClose와 같고,
// 물을 것이 없으면 바로 참을 부른다. 참이면 host가 저장한다. 모두 저장은 묻지 않는다.
//
// saveEnded는 confirmSave가 참으로 답한 저장이 끝났다는 알림이다(없어도 된다 — confirmSave 없이
// 주면 창 열기가 InvalidArgument). 참으로 답한 저장마다 한 번 부른다. saved는 이 에셋이
// 저장됐는지다. 실패했거나, 끊긴 참조를 묻는 창에서 사용자가 그만뒀으면 거짓이다. 그 창이 열려
// 있는 동안에는 부르지 않는다. release 뒤에는 부르지 않는다. 저장하는 동안만 바꿔 둔 것을 되돌리는
// 데 쓴다:
//
//   content.saveEnded = Delegate<void(bool)>::CreateLambda(
//       [self](bool) noexcept { self->ShowEditedMesh(); });
//
// companions는 이 에셋과 함께 저장할 다른 에셋(딸린 패키지)을 out 끝에 붙인다(없어도 된다 —
// Docs/Design/Font 17.4절). 따로 저장하면 디스크에서 서로 어긋나는 것만 준다: 글꼴의 페이지
// 텍스처. host는 그 가운데 열려 있고 저장하지 않은 것만 본다. 하나라도 있으면 창 제목에 "*"가
// 붙고, 이 에셋의 Save가 그것들을 먼저 저장한다(하나가 실패하면 이 에셋은 저장하지 않는다).
// 끝내기 물음은 열린 모든 패키지를 이미 세므로 따로 줄 것이 없다. 프레임마다 불리므로 가볍게
// 만들고 아무것도 바꾸지 않는다. 오류(할당 실패)면 Save가 그 오류로 실패한다.
//
//   content.companions = Delegate<Result<void>(Array<AssetId>&)>::CreateLambda(
//       [self](Array<AssetId>& out) noexcept { return self->AppendPages(out); });
//
//   content.hasUnapplied = Delegate<bool()>::CreateLambda([self] { return self->IsApplyNeeded();
//   }); content.confirmClose = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
//       [self](AssetEditorCloseReply&& reply) { return self->AskBeforeClose(Move(reply)); });
//
// toolBarEnd는 창 툴바 줄의 오른쪽 끝에 놓을 요소다(없어도 된다 — Docs/Design/MeshEditor 20.5절
// MXR20, UE FAssetEditorToolkit::AddToolbarWidget). 읽기 전용 창이면 Read Only 표시의 왼쪽이다.
// 원하는 폭을 다 받고 세로로는 가운데이며, 좁은 창에서는 툴바의 칸이 먼저 넘침 메뉴로 들어간다.
// 툴바를 다시 지어도 그대로 남는다. host는 release를 부른 뒤 줄에서 빼고, element와 함께 놓는다.
//
//   content.toolBarEnd = SharedPtr<ui::Element>(shortcuts);
//
// layoutVariant는 배치를 따로 저장할 묶음 이름이다(영문자·숫자, 리터럴 — 비면 편집기의 배치다). 한
// 편집기가 탭이 다른 창을 만들 때 쓴다: 머티리얼 편집기의 함수 창에는 Platform Stats가 없어, 배치를
// 함께 쓰면 함수 창을 닫을 때마다 머티리얼 창의 그 탭 자리가 사라진다.
struct AssetEditorContent {
    SharedPtr<ui::Element> element{};
    SharedPtr<ui::CommandList> commands{};
    SharedPtr<ui::CommandList> elementCommands{};
    SharedPtr<ui::DockManager> docks{};
    SharedPtr<ui::Element> toolBarEnd{};
    StringView layoutVariant{};
    Delegate<void()> release{};
    Delegate<bool()> hasUnapplied{};
    Delegate<Result<void>(AssetEditorCloseReply&&)> confirmClose{};
    Delegate<Result<void>(AssetEditorCloseReply&&)> confirmSave{};
    Delegate<void(bool saved)> saveEnded{};
    Delegate<Result<void>(Array<AssetId>&)> companions{};
    ModuleLease lease{};
};

// 창 내용 공장이다. 오류: 재료가 모자람 InvalidArgument·NotReady, 내용 짓기의 오류.
using AssetEditorFactory = Delegate<Result<AssetEditorContent>(const AssetEditorArgs&)>;
// 셸 self-test가 열린 편집기 창 내용(공장이 돌려준 element)에 부르는 검사다(MaterialEditor
// 5.8절 ME1c2 세부 9 — 패널 검사 PanelSelfCheck와 같은 모양). 셸이 모르는 내용 안 동작(그래프
// 보기·연결선 모양 등)을 편집기 모듈이 본다. 실패는 모듈이 Error 로그로 남기고 거짓이다.
using AssetEditorSelfCheck =
    Delegate<bool(ui::Element& content, const PanelSelfCheckContext& context)>;

// 에셋 편집기 등록이다(MaterialEditor 5.7절 — UE FAssetEditorToolkit 등록 자리). name은 영문자·
// 숫자(1–52바이트, `GenericAssetEditor`는 예약)이고 등록부가 복사한다. displayName은 사람에게
// 보이는 편집기 이름이다(UE GetBaseToolkitName "Material Editor" — Window 메뉴 탭 묶음 머리글, 비면
// InvalidArgument, 등록부가 옮겨 쥔다). 창 크기는 첫 창 크기(논리 픽셀)다. 둘 다
// 0(기본)이면 주 창이 놓인 모니터 작업 영역의 65%이고(UE MainFrameModule.cpp StandaloneToolkit 창),
// 하나만 0이면 InvalidArgument다.
// layoutVersion은 배치 판이다(기본 배치를 바꾸면 올린다 — 다르면 저장 배치를 버린다). lease는
// 등록한 모듈의 코드 lease다(등록이 남은 동안 공장·release 코드를 보존한다).
//
// 사용 예(편집기 모듈 Startup):
//   auto token = shell->Extensions().RegisterAssetEditor(
//       materialType, {.name = "MaterialEditor",
//                      .displayName = Loc("MaterialEditor.Name", "Material Editor"),
//                      .make = AssetEditorFactory::CreateLambda(
//                          [this](const AssetEditorArgs& args) noexcept { return Make(args); }),
//                      .lease = context.Lease()});
struct AssetEditorDesc {
    StringView name{};
    Text displayName{};
    AssetEditorFactory make{};
    uint32 windowWidth = 0;
    uint32 windowHeight = 0;
    uint32 layoutVersion = 1;
    // 선택이다(비면 self-test가 내용 검사를 하지 않는다 — AssetEditorSelfCheck).
    AssetEditorSelfCheck selfCheck{};
    // 선택이다. self-test가 검사할 에셋을 만든다. 기본값의 에셋으로 볼 것이 있으면 비워 둔다.
    AssetEditorSampleMaker makeSample{};
    ModuleLease lease{};
};

} // namespace rocks::editor
