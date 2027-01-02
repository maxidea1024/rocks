#pragma once

#include "../Modes/LevelEditCommands.h"
#include "../Selection/LevelActorMenu.h"
#include "../Selection/LevelDeletion.h"
#include "LevelNavigationDisplay.h"
#include "LevelSelectionOutline.h"
#include "LevelViewportAssetDrop.h"
#include "LevelViewportDropPreview.h"
#include "LevelViewportDebugTexts.h"
#include "LevelViewportMenus.h"
#include "LevelViewportPicking.h"
#include "LevelViewportToolbarContext.h"
#include "LevelViewportTryoutBar.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <EditorViewport/EditorViewportSnapKeys.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class Application;
class CommandList;
class Frame;
class MenuAnchor;
class MenuBuilder;
class Overlay;
class TextLabel;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorCommands;
class EditorNotifications;
class EditorViewportGizmoGuideView;
class LevelViewportKeys;
class LevelViewportLegendView;
class EditorLevelSession;
class EditorWorldSource;
class LevelModeCommands;
class LevelViewportGizmo;
class LevelViewportInteraction;
class LevelViewportPreferences;
class LevelViewportTracker;
class LevelViewportTransition;
class MenuRegistry;
class PlacementMenus;
class SceneViewRegistry;
class ShellAssetBrowsing;
class ShellMenuToolBar;
class ShellSceneRendering;
class ShellLightingState;
class ShellLightingViews;
class ShellNavigationState;
class ShellTryoutState;
struct PanelSelfCheckContext;

// 레벨 viewport 패널 재료다(Docs/Design/RocksStrata 37.12절 5). 포인터는 모두 패널보다 오래 산다
// (셸 서비스·모듈 객체). null이면 그 몫이 빠진다(시험 — 아래 각 줄).
struct LevelViewportPanelArgs {
    // 셸 장면 렌더 서비스다(null이면 장면을 그리지 않고 안내 글이 보인다).
    ShellSceneRendering* scenes = nullptr;
    // view 등록부다(null이면 scenes의 것 — 시험이 따로 준다, scenes도 없으면 view를 걸지 않는다).
    SceneViewRegistry* views = nullptr;
    // 셸 명령 등록부다(null이면 Warning 뒤 명령 키·툴바 명령 항목이 없다).
    EditorCommands* commands = nullptr;
    // 셸 메뉴 등록부다(null이면 Warning 뒤 툴바가 없다).
    MenuRegistry* menus = nullptr;
    // 셸 Tryout 상태다(null이면 Tryout이 없는 것으로 본다).
    const ShellTryoutState* tryout = nullptr;
    // Tryout 게임 화면 자리의 등록부다(53.2절 STD380 — null이면 게임 화면을 보이지 않는다).
    TryoutViewports* tryoutViewports = nullptr;
    // 구운 조명 상태다(null이면 다시 구우라는 알림이 없다). 패널보다 오래 산다.
    ShellLightingState* lighting = nullptr;
    // 구운 조명을 보는 보기 모드의 자료를 만드는 셸이다(null이면 그 모드에 자료가 오지 않는다).
    // 패널보다 오래 산다.
    ShellLightingViews* lightingViews = nullptr;
    // navmesh 상태다(null이면 다시 지으라는 알림이 없다). 패널보다 오래 산다.
    ShellNavigationState* navigation = nullptr;
    // 지금 viewport를 아는 곳이다(null이면 배치가 이 패널을 모른다 — 원점).
    LevelViewportTracker* tracker = nullptr;
    // viewport 값 저장이다(Realtime·노출 — null이면 저장하지 않고 UE 기본값으로 시작한다).
    LevelViewportPreferences* preferences = nullptr;
    // 다른 패널의 키가 오는 길이다(37.17절 STD276 — 첫 패널이 tracker로 잇는다. null이면 잇지
    // 않는다).
    LevelViewportKeys* keys = nullptr;
    // 호스트 설정 문맥이다(null이면 preferences를 붙이지 않고 — 메모리 값만 — 조작 설정도
    // 기본값이다).
    config::ConfigContext* settings = nullptr;
    // 셸 에셋 세션이다(self-check가 엔진 큐브를 놓는다 — null이면 picking 검사를 건너뛴다).
    EditorAssetSession* assets = nullptr;
    // 편집 모드다(null이면 모드가 없다 — 51장).
    EditorModeManager* modes = nullptr;
    // 모드를 켜는 명령이다(null이면 이 패널은 모드 단축키를 듣지 않는다). 주 창은 창 명령으로도
    // 듣는다. 떼어 낸 창의 viewport와, 키를 이 viewport에 보내는 패널이 이것으로 듣는다.
    const LevelModeCommands* modeCommands = nullptr;
    // 에셋 종류 등록부다(끌어 놓은 에셋으로 만들 Actor를 정한다 — 42.10절. null이면 어떤 에셋도
    // 놓을 수 없다).
    AssetKindRegistry* kinds = nullptr;
    // 배치 메뉴다(끌어 놓은 에셋을 Recent에 넣는다 — 36.3절 25. null이면 넣지 않는다). 패널보다
    // 오래 산다.
    PlacementMenus* placement = nullptr;
    // 도는 게임의 World다(54장 STD371 — null이면 조종을 놓을 수 없다). 패널보다 오래 산다.
    EditorWorldSource* tryoutWorld = nullptr;
    // 셸 알림이다(54.7절 — null이면 값을 가져온 결과를 로그에만 남긴다). 패널보다 오래 산다.
    EditorNotifications* notifications = nullptr;
    // 에셋 브라우저 연결이다(메뉴의 Browse to Asset(s) — null이면 그 묶음이 빠진다). 패널보다 오래
    // 산다.
    ShellAssetBrowsing* browsing = nullptr;
};

// 레벨 viewport 패널이다(Docs/Design/RocksStrata 37.12절 5 — UE SLevelViewport). 세로로 툴바 줄
// (`LevelEditor.ViewportToolbar` — 37.12절 6)과 viewport 칸(EditorViewportView + 가운데 안내 글)을
// 둔다. 명령 셋 "EditorViewport"를 자기 명령 목록에 묶어 보기 종류·보기 모드·Realtime·Frame
// Selected를 맡고(UE SEditorViewport::BindCommands), viewport 요소가 받지 않은 키를 목록에
// 넘긴다(Tryout 중 Tryout 키는 양보한다).
//
// view: 보는 World(EditorWorldSource)의 관찰자다. 열린 World가 있고 view 등록부가 있으면 그 World에
// 자기를 공급자로 건다(37.12절 2). World가 바뀌면 토큰을 놓고 새 World로 다시 건다(STD200).
//
// Realtime: 초깃값은 저장값이 있으면 그것, 없으면 원근이고 원격 세션이 아님이다(STD197 — UE
// EditorViewportLayout). 바뀌면 저장한다(STD203). 노출 덮어쓰기(렌더러 51.4.6절 PP1f5)도 같은
// 자리에 저장한다.
//
// Tryout: 게임 화면의 자리다(53장). 도는 동안 게임용 툴바와 게임 화면만 보이고 편집 화면은 숨는다.
// 끝나면 카메라·보기 모드가 그대로인 편집 화면으로 돌아온다. 조종을 놓으면(54.5절) 편집 화면이 게임
// World를 플레이어가 보던 자리에서 보인다. 다시 잡거나 끝나면 편집 카메라가 돌아온다.
//
// 사용 예(LevelEditor 패널 내용 함수):
//   auto panel = SharedPtr<LevelViewportPanel>::TryMake(allocator, allocator, *context.levels,
//                                                       context.shaper, args);
//   if (auto ready = panel.Value()->Initialize(); !ready) { return ...; }
//
// 편집 모드(51장 51.5절): 입력은 LevelViewportInteraction이 나눈다. 패널은 활성 모드의 표시를
// 격자와 gizmo 사이에 그리고, 지금 viewport이면 모드가 바라는 동안 프레임마다 Tick을 부른다. 조종을
// 놓은 동안에는 Tick만 부르고 입력과 표시는 건너뛴다(54장 STD396).
//
// 수명: 소멸 순서는 관찰자 해제 → view 토큰 → 툴바 → 요소(렌더 타깃)다(37.12절 5). 셸 UI 스레드
// 전용이다.
class LevelViewportPanel final : public ui::Element,
                                 private EditorWorldSourceListener,
                                 private EditorModeListener,
                                 private SceneViewProvider,
                                 private TryoutViewportSlot {
    ROCKS_UI_ELEMENT(LevelViewportPanel, Element)

public:
    static constexpr StringView MenuContextName = "LevelViewportPanel";

    LevelViewportPanel(Allocator& allocator, EditorLevelSession& session,
                       SharedPtr<ui::TextShaper> shaper,
                       const LevelViewportPanelArgs& args) noexcept;
    ~LevelViewportPanel() noexcept override;

    // 부품을 짓고 세션 관찰·view 등록·지금 viewport 등록을 시작한다. 두 번이면 AlreadyExists,
    // shaper가 없으면 InvalidArgument, 나머지는 할당 오류다.
    Result<void> Initialize() noexcept;

    EditorViewportView& Viewport() noexcept {
        return *viewport_;
    }

    const EditorViewportView& Viewport() const noexcept {
        return *viewport_;
    }

    // 편집 World를 보는 카메라다(조종을 놓은 동안에는 돌아갈 카메라다 — 레벨 섬네일).
    const EditorViewportCamera& EditCamera() const noexcept {
        return editCamera_.HasValue() ? editCamera_.Value() : viewport_->Navigation().Camera();
    }

    // 조종을 놓아 편집 화면이 게임 World를 보이는지다(시험·self-test).
    bool IsEjected() const noexcept {
        return editCamera_.HasValue();
    }

    // 이 패널이 보이는 레벨 세션이다.
    EditorLevelSession& Session() const noexcept {
        return session_;
    }

    // 패널 명령 목록이다(셋 "EditorViewport" — 없으면 null).
    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    // 툴바 공용 콤보가 다루는 viewport다(보기 종류·보기 모드·설정).
    const EditorViewportToolbarTarget& ToolbarTarget() const noexcept {
        return toolbarTarget_;
    }

    // 툴바다(메뉴 등록부가 없거나 아직 붙지 않았으면 null — self-check·시험).
    const ShellMenuToolBar* ToolBar() const noexcept {
        return toolBar_.Get();
    }

    // 보이는 안내 글이다(숨었으면 빈 Text — 시험·self-check).
    Text HintText() const noexcept;

    // 보이는 다시 구우라는 알림이다(숨었으면 빈 글 — 시험).
    StringView LightingNoticeText() const noexcept;

    // 보이는 navmesh를 다시 지으라는 알림이다(숨었으면 빈 글 — 시험).
    StringView NavigationNoticeText() const noexcept;

    // 두 알림의 바탕 상자다(Initialize 뒤 늘 있다 — 시험).
    const ui::Element* LightingNotice() const noexcept;
    const ui::Element* NavigationNotice() const noexcept;

    // 보기 모드 범례다(Initialize 뒤 늘 있다 — 시험).
    const LevelViewportLegendView* Legend() const noexcept {
        return legend_.Get();
    }

    // view를 쥐고 있는지다(시험).
    bool HasSceneView() const noexcept {
        return registration_.IsActive();
    }

    // 선택을 맞춘다(Frame Selected — 37.12절 8). 맞출 것이 없으면 아무 일도 하지 않는다.
    void FrameSelection() noexcept;
    // objects(Actor나 컴포넌트)를 맞춘다. 맞출 것이 없으면 아무 일도 하지 않는다.
    void FrameObjects(Span<const ObjectHandle> objects) noexcept;
    // Frame Selected를 할 수 있는지다(열린 레벨이 있고 선택이 비지 않음).
    bool CanFrameSelection() const noexcept;
    // viewport 값(Realtime·노출)을 저장한다(저장할 곳이 없으면 아무 일도 없다, 실패는 Warning).
    void SaveViewportSettings() noexcept;
    // 변환 gizmo다(Initialize 뒤 늘 있다 — 시험·툴바).
    LevelViewportGizmo* Gizmo() noexcept {
        return gizmo_.Get();
    }

    // viewport의 입력을 나누는 곳이다(Initialize 뒤 늘 있다 — 시험).
    LevelViewportInteraction* Interaction() noexcept {
        return interaction_.Get();
    }

    // gizmo를 끄는 중인지다.
    bool IsDraggingGizmo() const noexcept;

    // 지금 이동 격자(cm)다. 꺼졌거나 설정이 없으면 0이다.
    double LocationGrid() const noexcept {
        return args_.settings != nullptr ? snapping_.Current().location : 0.0;
    }

    // 지금 viewport가 바뀌었다(LevelViewportTracker — 모드 Tick은 지금 viewport만 돌린다).
    void OnCurrentViewportChanged() noexcept;

    // 모드 Tick의 타이머가 걸려 있는지다(시험).
    bool IsTickingMode() const noexcept {
        return static_cast<bool>(modeTimer_);
    }

    // gizmo 끌기 가이드 덧층이다(Initialize 뒤 늘 있다 — 시험·self-check).
    const EditorViewportGizmoGuideView* GizmoGuide() const noexcept {
        return guide_.Get();
    }

    // viewport picking 몫이다(42.9절 3 — 시험·self-check).
    LevelViewportPicking& Picking() noexcept {
        return picking_;
    }

    // 선택 외곽선 표시다(42.9절 5 — 시험).
    LevelSelectionOutline& Outline() noexcept {
        return outline_;
    }

    // LevelEditor 셋의 명령 목록이다(선택·보이기·Navigation 표시 — 셋이 없으면 null, 시험).
    const ui::CommandList* LevelCommands() const noexcept {
        return levelCommands_.Get();
    }

    // 셸 Generic 셋의 명령 목록이다(Delete·Select All·Undo·Redo — 셋이 없으면 null, 시험).
    const ui::CommandList* GenericCommands() const noexcept {
        return genericCommands_.Get();
    }

    // 디버그 글자다(37.19절 — 시험).
    const LevelViewportDebugTexts& DebugTexts() const noexcept {
        return debugTexts_;
    }

    // Tryout 게임 화면을 보이고 있는지다(시험).
    bool IsTryoutViewShown() const noexcept {
        return static_cast<bool>(tryoutView_);
    }

    // Tryout 동안의 툴바 줄이다(Initialize 뒤 늘 있다 — 시험·self-check).
    LevelViewportTryoutBar* TryoutBar() noexcept {
        return tryoutBar_.Get();
    }

    // 게임 화면과 편집 화면이 바뀔 때의 테두리다(시험·self-test).
    const LevelViewportTransition* Transition() const noexcept {
        return transition_.Get();
    }

    // 에셋 끌어 놓기 몫이다(42.10절 — 시험·self-check).
    LevelViewportAssetDrop& AssetDrop() noexcept {
        return assetDrop_;
    }

    // 끄는 동안의 미리보기다(42.10절 6 — 시험·self-check).
    LevelViewportDropPreview& DropPreview() noexcept {
        return dropPreview_;
    }

    // 오른쪽 메뉴의 section 묶음을 채운다(등록부의 채우기가 부른다 — 42.13절).
    void FillMenuSection(LevelViewportMenuSection section, ui::MenuBuilder& menu) noexcept;

    // 셸 self-check다(37.12절 10 — 툴바 묶음·명령 실행·안내 글). 실패마다 Error 뒤 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    // 다른 패널(Outliner)이 받지 않은 키를 받는다(37.17절 STD276). 선택에 쓰는 명령(Frame
    // Selected·변환 모드·gizmo 순환·좌표계 순환)만 듣고, Tryout 키는 창 목록에 양보한다. 명령을
    // 실행했으면 참이다(목록이 없거나 묶인 명령이 꺼졌으면 거짓 — 부르는 쪽이 키를 위로 넘긴다).
    bool ProcessForwardedKey(const ui::KeyChord& chord, bool repeat) noexcept;
    // 누름이 이 패널을 지금 viewport로 정한다(UE SetCurrentViewport — 마우스가 viewport에 들어갈
    // 때·누를 때). 누름은 그대로 자식에게 간다.
    ui::PointerReply OnPreviewPointerDown(const ui::PointerEvent& event) noexcept override;
    // Asset Browser에서 끌어 온 에셋을 레벨에 놓는다(42.10절). viewport 칸 밖(툴바 줄)과 다른
    // 끌기는 받지 않는다. 놓으면 이 패널이 지금 viewport가 되고 초점을 받는다.
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    // 실제 렌더러로 클릭·사각형 선택을 본다(42.9절 6 — 버려도 되는 프로젝트의 열린 레벨에서만,
    // 놓은 큐브와 선택 기록은 되돌린다).
    bool CheckPicking(const PanelSelfCheckContext& context) noexcept;
    // gizmo를 끄는 도중의 가이드를 본다(42.8절 8 — CheckPicking과 같은 조건, 기록은 되돌린다).
    bool CheckGizmoGuides(const PanelSelfCheckContext& context) noexcept;
    // 편집 모드의 단축키와 Modes 패널을 본다(51.9절 — CheckPicking과 같은 조건, Selection으로
    // 되돌린다).
    bool CheckModes(const PanelSelfCheckContext& context) noexcept;
    // 등록된 모드마다 바닥 위에서 켜고 EditorMode::SelfCheck를 부른다(51.9절 — CheckPicking과 같은
    // 조건, 레벨과 카메라는 되돌린다).
    bool CheckRegisteredModes(const PanelSelfCheckContext& context) noexcept;

    // 놓은 큐브 위에 에셋을 끌어 놓아 닿은 자리에 생기는지 본다(42.10절 8 — CheckPicking과 같은
    // 조건, 기록은 되돌린다).
    bool CheckAssetDrop(const PanelSelfCheckContext& context) noexcept;
    // 조종을 놓은 화면에서 게임 Actor를 고르고 옮기는지 본다(54.5절 — 게임 World에 둔 큐브는
    // 지운다).
    bool CheckTryoutEditing(const PanelSelfCheckContext& context) noexcept;
    // 놓은 화면의 Keep Simulation Changes 검사다(54.7절). 편집 레벨은 undo로 되돌린다.
    bool CheckTryoutKeeping(const PanelSelfCheckContext& context) noexcept;
    // 적용한 picking 결과가 target개가 될 때까지 셸 프레임을 돌린다. 상한 시간 안에 안 되거나 셸이
    // 그리지 못하면 false다. self-check에서만 쓴다.
    bool DrawUntilPickApplied(const PanelSelfCheckContext& context, uint64 target) noexcept;
    // pixel을 거듭 눌러 wanted 하나만 골라질 때까지 셸 프레임을 돌린다(메시가 올라와 그려진 뒤에야
    // 골라진다). 상한 시간 안에 안 되거나 셸이 그리지 못하면 false다. self-check에서만 쓴다.
    bool ClickUntilPicked(const PanelSelfCheckContext& context, IntVec2 pixel,
                          ObjectHandle wanted) noexcept;

    void OnWorldReleasing(EditorWorldSource& source) noexcept override;
    void OnWorldChanged(EditorWorldSource& source) noexcept override;
    void OnFrameRequested(EditorWorldSource& source,
                          Span<const ObjectHandle> objects) noexcept override;
    void OnWorldAdvanced(EditorWorldSource& source, bool structureChanged) noexcept override;
    void OnActiveModeLeaving(EditorModeManager& modes, EditorMode* mode) noexcept override;
    void OnActiveModeChanged(EditorModeManager& modes, StringView previous) noexcept override;
    void OnUpdateRequested(EditorModeManager& modes) noexcept override;
    void OnGizmoModeTaken(EditorModeManager& modes,
                          const Optional<EditorViewportGizmoMode>& mode) noexcept override;
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override;
    void OnSceneViewDrawn() noexcept override;
    void OnWorldFrameStarting() noexcept override;
    void OnSceneChanged() noexcept override;
    Result<void> DrawSceneViewElements(const render::ViewDesc& view,
                                       SceneViewElements& out) noexcept override;
    Result<void> CollectEditorPicks(const render::ViewDesc& view,
                                    Array<render::EditorPickRequest>& out) noexcept override;
    void OnEditorPickResult(const render::EditorPickResult& result) noexcept override;
    void OnEditorPickResultLost() noexcept override;

    // world를 보는 지금 viewport가 따로 있으면 거짓이다(그 viewport가 시점을 알린다).
    bool SharesViewWith(const World& world) const noexcept;
    // 이 화면에 그릴 활성 모드다(없거나 조종을 놓았으면 null — 54장 STD396).
    EditorMode* ShownMode() const noexcept;
    // 조종을 놓으면 모드를 건너뛰고, 편집 화면이 돌아오면 모드로 돌아간다(IsEjected가 정한다).
    void UpdateSkippedModes() noexcept;
    // 활성 모드의 표시를 낸다. 실패는 모드가 바뀔 때까지 한 번만 Error로 남기고 나머지를 그린다.
    void DrawMode(SceneViewElements& out) noexcept;
    // 지금 viewport이고 활성 모드가 Tick을 바라는지다.
    bool TicksMode() const noexcept;
    // 활성 모드의 Tick이나 사라지는 스냅 점이 있으면 프레임 타이머를 걸고, 아니면 놓는다.
    void UpdateModeTimer() noexcept;
    void TickMode(double seconds) noexcept;

    // viewport 클릭·사각형을 picking 대기열에 넣는다(42.9절 2·3 — 실패는 Warning).
    void RequestClickPick(const EditorViewportClick& click) noexcept;
    // 소켓 스냅이 켜져 있고 소켓을 누르거나 그릴 수 있는 화면인지다(42.11절 9).
    bool UsesSockets() const noexcept;
    // 소켓의 마름모를 누른 클릭이면 고른 Actor들을 붙이고 참이다.
    bool AttachToClickedSocket(const EditorViewportClick& click) noexcept;
    void RequestMarqueePick(const EditorViewportMarquee& marquee) noexcept;
    // 오른쪽으로 누른 자리에 메뉴를 연다(42.13절 — LevelViewportPanelMenu.cpp). 결과를 기다리는
    // 동안 다시 누르기 시작했으면(비행) 열지 않는다.
    void OpenMenu(const EditorViewportClick& click,
                  const render::EditorPickResult& result) noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    // 그 메뉴의 View Options 명령과 Actor 명령을 list에 잇는다.
    Result<void> MapMenuCommands(ui::CommandList& list) noexcept;
    // 메뉴를 연 자리에 카메라를 맞춘다.
    void GoToMenuLocation() noexcept;
    // 처음 고른 것의 자리와 회전으로 카메라를 옮긴다(원근에서만).
    void MoveCameraToObject() noexcept;
    void MoveObjectToCamera() noexcept;
    bool CanMoveObjects() const noexcept;
    Result<void> ShowTryoutView(const SharedPtr<ui::Element>& view,
                                const SharedPtr<ui::Element>& toolBarHint) noexcept override;
    void HideTryoutView() noexcept override;
    bool CanEjectTryoutView() const noexcept override;
    void EjectTryoutView(const Optional<TryoutViewPoint>& point) noexcept override;
    TryoutViewPoint EjectedViewPoint() const noexcept override;
    Optional<TryoutEjectedView> EjectedView() const noexcept override;
    // 게임 화면과 그 툴바를 뗀다(없으면 툴바만 닫는다).
    void RemoveTryoutView() noexcept;
    // 조종을 놓은 화면이면 편집 World, 편집 카메라, 고른 Realtime으로 돌아간다.
    void RestoreEditView() noexcept;
    // 화면이 볼 World의 디버그 글자를 놓는다. 게임이 중단점에 멈춰 들어갈 수 없으면 앞 글자를 두고
    // 다음 배치에서 다시 한다.
    void ShowDebugTexts() noexcept;
    // 카메라를 바꾼다(실패는 Warning).
    void ShowCamera(const EditorViewportCamera& camera) noexcept;
    // 편집 화면에 키보드 초점을 준다(창 밖이면 무동작, 실패는 Warning).
    void FocusViewport() noexcept;
    void AdjustTryoutView(render::ViewDesc& view) noexcept override;
    // 편집 화면(viewport·글자·가이드)을 보이거나 숨긴다.
    void SetEditViewShown(bool shown) noexcept;

    // 끌어 놓기와 미리보기가 쓰는 셸 재료다.
    LevelViewportAssetDropArgs MakeDropArgs() noexcept;
    // 배치 메뉴와 같은 문맥이다(끌어 놓은 에셋을 Recent에 넣을 때 쓴다).
    LevelEditorMenuContext PlacementContext() noexcept;
    // 미리보기를 지우고, 보이던 것이 있었으면 다시 그린다.
    void EndDropPreview() noexcept;
    // 놓기가 끝났으면 세워 둔 미리보기를 지운다(42.10절 6).
    void SettleDropPreview() noexcept;
    // 장면 프레임이 도는 viewport인지다(거짓이면 picking 결과가 오지 않는다).
    bool DrawsScene() const noexcept;
    // picking·외곽선을 지금 레벨에 건다(레벨이 바뀔 때).
    void ConnectSelection() noexcept;

    Result<void> BuildCommands() noexcept;
    // 셸 Generic 편집 명령과 Select All의 목록을 만든다(47.6.1절 9). 셋이 없으면 Warning 뒤 목록이
    // 없다.
    Result<void> BuildGenericCommands() noexcept;
    // 모드를 켜는 단축키다(받았으면 참).
    bool ProcessModeKey(const ui::KeyChord& chord, bool repeat) const noexcept;
    // LevelEditor 셋의 선택·보이기 명령 목록을 만든다(44.4.2절 5 — Escape·Ctrl+D 계열·H 계열,
    // Outliner와 같은 매핑). 셋이 없으면 Warning 뒤 목록이 없다.
    Result<void> BuildLevelCommands() noexcept;
    // 툴바를 짓는다(창에 붙은 뒤 Arrange가 한 번 부른다 — Application이 있어야 한다).
    void BuildToolBar() noexcept;
    // 열린 World에 view를 다시 건다(앞 토큰을 놓는다).
    void ConnectView() noexcept;
    // gizmo를 지금 레벨 선택에 건다(실패는 Warning).
    void ConnectGizmo() noexcept;
    // gizmo 모드·좌표계가 바뀌었다(툴바 Transform 묶음을 다시 짓는다 — 좌표계 아이콘).
    void OnGizmoChanged() noexcept;
    void UpdateHint() noexcept;
    // 왼쪽 위의 "LIGHTING NEEDS TO BE REBUILT"를 맞춘다(Docs/Design/Ignis 14.16.7절).
    void UpdateLightingNotice() noexcept;
    // 그 아랫줄의 "NAVMESH NEEDS TO BE REBUILT"를 맞춘다(Docs/Design/Navigation 15.7절).
    void UpdateNavigationNotice() noexcept;
    void OnViewChanged() noexcept;
    // 보기 모드를 셸에 알리고 범례를 맞춘다(Docs/Design/Ignis 14.19.7절).
    void UpdateLightingView() noexcept;
    void UpdateLegendNote() noexcept;
    // 저장된 viewport 값을 넣는다(처리기를 달기 전 — 시작 값을 다시 저장하지 않는다).
    void ApplySavedSettings() noexcept;
    // 조작 설정(EditorViewportSettings)을 조작에 넣는다(37.15절 2 — 시작·Sync마다). 문맥에
    // 등록되지 않았으면 기본값이고 Warning 한 번이다.
    void ApplyControlSettings() noexcept;
    // 설정 Sync가 끝났다(조작 설정과 navmesh 표시를 맞춘다).
    void OnSettingsSynced() noexcept;
    // Tryout 중 Tryout 키면 참이다(창 목록이 받는다 — Outliner와 같다).
    bool YieldsToTryout(const ui::KeyChord& chord) const noexcept;

    Allocator& allocator_;
    // 편집 레벨이다(배치·메뉴가 고치는 것).
    EditorLevelSession& session_;
    // 편집 World와 게임 World 가운데 보일 것을 고른다(args_.tryoutWorld가 없으면 null).
    UniquePtr<EditorWorldView> worldView_;
    // 화면이 보고 고치는 World다(worldView_, 없으면 session_).
    EditorWorldSource* worldSource_;
    SharedPtr<ui::TextShaper> shaper_;
    LevelViewportPanelArgs args_;
    SceneViewRegistry* views_ = nullptr;
    // 툴바 채우기 문맥 객체다(툴바보다 먼저 선언 — 툴바가 가리킨다).
    LevelViewportToolbarContext toolbarContext_;
    EditorViewportToolbarTarget toolbarTarget_;
    SharedPtr<ui::CommandList> commands_;
    // 넘겨 받는 키의 목록이다(같은 셋·바인딩, 동작은 commands_로 잇는다 — 37.17절 2).
    SharedPtr<ui::CommandList> forwardedCommands_;
    // Generic 편집 명령을 모드에 먼저 묻는다(목록이 가리킨다).
    LevelEditCommands edits_;
    LevelDeletion deletion_;
    // 셸 Generic 셋을 매핑한 목록이다(편집 명령·Select All).
    SharedPtr<ui::CommandList> genericCommands_;
    // LevelEditor 셋을 매핑한 목록이다(선택·보이기).
    SharedPtr<ui::CommandList> levelCommands_;
    SharedPtr<EditorViewportView> viewport_;
    // gizmo 끌기 가이드 덧층이다(42.8절 8 — viewport와 같은 자리, gizmo가 쓴다).
    SharedPtr<EditorViewportGizmoGuideView> guide_;
    // 스냅 설정과 누르고 있는 스냅 키다(42.11절 — gizmo와 명령 목록이 쓴다).
    EditorViewportSnapping snapping_;
    EditorViewportSnapKeys snapKeys_{snapping_};
    float shownGizmoScale_ = 1.0f;
    // 변환 gizmo다(Docs/Design/RocksStrata 42.8절 2 — viewport 입력 hook, 요소보다 먼저 푼다).
    UniquePtr<LevelViewportGizmo> gizmo_;
    // gizmo와 picking을 묶은 viewport 입력 hook이다(42.9절 2 — gizmo보다 먼저 푼다).
    UniquePtr<LevelViewportInteraction> interaction_;
    // viewport 클릭·사각형 선택(42.9절 3·4)과 선택 외곽선 표시(42.9절 5)다.
    LevelViewportPicking picking_;
    // 오른쪽 메뉴다(42.13절). 문맥의 location이 누른 자리다.
    LevelEditorMenuContext menuContext_{};
    LevelActorMenu actorMenu_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    LevelSelectionOutline outline_;
    // 편집 World의 디버그 글자와 navmesh 표시 전환이다(37.19절).
    LevelViewportDebugTexts debugTexts_;
    LevelNavigationDisplay navigationDisplay_;
    // 에셋 끌어 놓기(42.10절)다.
    LevelViewportAssetDrop assetDrop_;
    LevelViewportDropPreview dropPreview_;
    SharedPtr<ui::Overlay> toolBarHost_;
    // Tryout 동안 위 자리에 보이는 툴바 줄이다(53.5d절).
    SharedPtr<LevelViewportTryoutBar> tryoutBar_;
    // 끼운 Tryout 게임 화면이다(없으면 null — 편집 화면이 보인다).
    SharedPtr<ui::Element> tryoutView_;
    // 조종을 놓은 동안 돌아갈 편집 카메라다.
    Optional<EditorViewportCamera> editCamera_;
    // 화면이 바뀐 것을 알리는 테두리다(53.5b절). 게임 화면보다 앞에 그린다.
    SharedPtr<LevelViewportTransition> transition_;
    SharedPtr<ui::TextLabel> hint_;
    // 조명 알림 글과 그 바탕 상자다.
    SharedPtr<ui::TextLabel> lightingNotice_;
    SharedPtr<ui::Frame> lightingNoticeBox_;
    // navmesh 알림 글과 그 바탕 상자다.
    SharedPtr<ui::TextLabel> navigationNotice_;
    SharedPtr<ui::Frame> navigationNoticeBox_;
    SharedPtr<LevelViewportLegendView> legend_;
    UniquePtr<ShellMenuToolBar> toolBar_;
    SceneViewRegistration registration_;
    // 설정 Sync 알림 구독이다(args_.settings가 있을 때).
    DelegateHandle synced_{};
    // 모드 Tick의 프레임 타이머와 그것을 건 Application이다(걸지 않았으면 null).
    SharedPtr<ui::UiTimer> modeTimer_;
    const ui::Application* modeTimerApp_ = nullptr;
    // 타이머 실패와 모드 표시 실패를 알렸는지다(되풀이하지 않는다).
    bool modeTimerFailed_ = false;
    bool modeDrawFailed_ = false;
    bool watchingModes_ = false;
    // 다시 구울 물체 수가 바뀐 알림 구독이다(args_.lighting이 있을 때).
    DelegateHandle unbuiltChanged_{};
    // texel 상태가 있는지 바뀐 알림 구독이다(args_.lightingViews가 있을 때).
    DelegateHandle texelStatesChanged_{};
    // navmesh를 다시 지으라고 알려야 하는지 바뀐 알림 구독이다(args_.navigation이 있을 때).
    DelegateHandle needsNavigationChanged_{};
    // 보이는 안내 글이다(null이면 숨음).
    const TextLiteral* hintShown_ = nullptr;
    bool initialized_ = false;
    bool listening_ = false;
    bool tracked_ = false;
    // Tryout 게임 화면 자리로 등록했는지다.
    bool slotted_ = false;
    bool preferencesAttached_ = false;
    // 조작 설정이 없음을 알렸는지다(한 번만 Warning).
    bool controlSettingsMissingNoted_ = false;
    // 툴바를 지으려 했는지다(실패해도 다시 하지 않는다 — Warning 한 번).
    bool toolBarTried_ = false;
};

} // namespace rocks::editor
