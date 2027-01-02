#pragma once

#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <EditorFramework/Rendering/SceneViewCamera.h>
#include <EditorFramework/Rendering/SceneViewTarget.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportDisplay.h>
#include <EditorViewport/EditorViewportExposure.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <EditorViewport/EditorViewportRedraw.h>
#include <EditorViewport/EditorViewportVisualization.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <UiCore/Element.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/KeyReply.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::ui {

class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class ShellSceneRendering;

// 편집 viewport 요소다(Docs/Design/RocksStrata 37.11절 6 — UE SEditorViewport와
// FEditorViewportClient의 입력 몫). 셸 장면 렌더 서비스의 렌더 타깃을 요소 사각형에 1:1로 그리고,
// 배치 물리 크기로 타깃을 만들거나 리사이즈하며(같은 프레임의 그리기 앞 hook이 새 크기로 그린다 —
// STD199), 포인터·키·프레임 시간을 조작(EditorViewportNavigation)으로 넘긴다.
//
// view: 셸 view 공급자(ST9b3)가 프레임마다 FillView로 ViewDesc를 받는다(handle은 매번 서비스에서
// 다시 읽는다 — STD200). 장면 프레임이 이 view를 그린 뒤 NotifySceneFrame이 다시 그리기를 건다.
//
// Realtime: 켜져 있으면 프레임 타이머를 쥐어 매 프레임 다시 그린다(STD197). 꺼져 있으면 마지막으로
// 그린 뒤 바뀜(카메라·크기·보기 종류·보기 모드·Frame·RequestRedraw)이 있을 때만 FillView가 채운다
// (37.13절 4 — UE bNeedsRedraw, 그 밖에는 지난 이미지를 그대로 그린다). 저장은 레벨 viewport가
// 한다(STD203 — ST9b3).
//
// 수명: scenes는 요소보다 오래 산다(셸 서비스). null이면(셸 밖·시험) 배경만 그리고 view를 내지
// 않는다. 요소가 부서질 때 렌더 타깃을 놓는다 — view 토큰은 그 전에 놓아야 한다(STD200).
//
// 사용 예(레벨 viewport 패널):
//   auto view = SharedPtr<EditorViewportView>::TryMake(allocator, allocator, context.scenes,
//                                                      EditorViewportType::Perspective);
//   view.Value()->SetOnRealtimeChanged(EditorViewportView::RealtimeChangedHandler::CreateLambda(
//       [this](bool realtime) noexcept { SaveRealtime(realtime); }));
//   ...view 공급자 안에서:
//   if (view->FillView(desc, id, true)) { ...보낸다... }
class ROCKS_EDITORVIEWPORT_API EditorViewportView final : public ui::Element,
                                                          public EditorViewportDisplay {
    ROCKS_UI_ELEMENT(EditorViewportView, Element)

public:
    using RealtimeChangedHandler = Delegate<void(bool)>;
    using ViewChangedHandler = Delegate<void()>;
    using ExposureCommittedHandler = Delegate<void()>;
    using ShowOptionChangedHandler = Delegate<void()>;

    // Realtime 초깃값은 UE 기본이다(원근 켬·직교 끔 — STD197).
    EditorViewportView(Allocator& allocator, ShellSceneRendering* scenes,
                       EditorViewportType type) noexcept;
    ~EditorViewportView() noexcept override;

    EditorViewportNavigation& Navigation() noexcept {
        return navigation_;
    }

    const EditorViewportNavigation& Navigation() const noexcept {
        return navigation_;
    }

    // 지금 Realtime으로 도는지다(덮어쓴 값이 있으면 그 값이다).
    bool IsRealtime() const noexcept {
        return realtimeOverride_.HasValue() ? realtimeOverride_.Value() : realtime_;
    }

    // 사용자가 고른 Realtime이다(저장할 값 — 덮어쓴 값을 보지 않는다).
    bool ChosenRealtime() const noexcept {
        return realtime_;
    }

    // 고른 Realtime 대신 쓸 값을 정한다(빈 값이면 고른 값으로 돌아간다 — UE AddRealtimeOverride).
    // 고른 값과 저장은 그대로이고, 있는 동안 Realtime 명령은 꺼진다. 바뀌면 바뀜 처리기를 부르고
    // 다시 그린다.
    void SetRealtimeOverride(Optional<bool> realtime) noexcept;
    bool HasRealtimeOverride() const noexcept {
        return realtimeOverride_.HasValue();
    }

    // Realtime을 바꾼다(같으면 아무 일도 없다). 바뀌면 Realtime 처리기와 바뀜 처리기를 부르고 다시
    // 그린다.
    void SetRealtime(bool realtime) noexcept;
    void SetOnRealtimeChanged(RealtimeChangedHandler&& handler) noexcept;

    // Realtime이 꺼져 있어도 프레임을 이어서 받는다(장면이 스스로 움직이는 동안 — 미리보기의 도는
    // 조명). 사용자가 고른 Realtime 값은 그대로다. 그릴 일은 주인이 RequestRedraw로 알린다.
    void SetKeepsDrawing(bool keeps) noexcept;

    // 켜면 조명이 있는 보기 모드와 시각화 대신 Unlit으로 그린다(같으면 아무 일도 없다). 머티리얼의
    // 색을 그대로 보이는 보기가 쓴다. ViewMode와 Visualization은 사용자가 고른 값 그대로다.
    //
    // 사용 예(정점 색 보기를 켜는 동안):
    //   view.SetUnlitOverride(showsVertexColors);
    void SetUnlitOverride(bool overridden) noexcept;

    bool IsUnlitOverridden() const noexcept {
        return unlitOverride_;
    }

    // 바닥 격자를 보이는가다(37.14절 5 — UE Show > Grid, 기본 켬·저장하지 않음).
    bool IsGridVisible() const noexcept {
        return gridVisible_;
    }

    // 바닥 격자 보임을 바꾼다(같으면 아무 일도 없다). 바뀌면 다시 그리고 바뀜 처리기를 부른다.
    void SetGridVisible(bool visible) noexcept;

    // 볼륨 라이트맵의 표본을 구로 보이는가다(Docs/Design/Ignis 14.19.5·14.19.7절 — UE Show >
    // Visualize > Volumetric Lightmap, 기본 끔). 저장은 레벨 viewport가 한다.
    bool IsVolumeLightmapSamplesVisible() const noexcept {
        return volumeLightmapSamplesVisible_;
    }

    // 표본의 보임을 바꾼다(같으면 아무 일도 없다). 바뀌면 다시 그리고, 표시 설정 처리기와 바뀜
    // 처리기를 부른다.
    void SetVolumeLightmapSamplesVisible(bool visible) noexcept;

    // 가상 텍스처에만 그리는 물체도 보이는가다(Docs/Design/VirtualTexture 9.1.5절 — UE Show >
    // Developer > Virtual Texture Primitives, 기본 끔). 저장은 레벨 viewport가 한다.
    bool IsVirtualTexturePrimitivesVisible() const noexcept {
        return virtualTexturePrimitivesVisible_;
    }

    // 그 물체의 보임을 바꾼다. 알리는 것은 SetVolumeLightmapSamplesVisible과 같다.
    void SetVirtualTexturePrimitivesVisible(bool visible) noexcept;

    // 저장하는 표시 설정이 바뀌면 부른다(레벨 viewport가 저장한다). 빈 처리기는 뗀다.
    void SetOnShowOptionChanged(ShowOptionChangedHandler&& handler) noexcept;

    EditorViewportType ViewportType() const noexcept {
        return navigation_.Camera().type;
    }

    // 보기 종류를 바꾼다(37.12절 4 — 같으면 아무 일도 없다). 다음 view는 cut이고 Realtime은
    // 그대로다(UE SetViewportType도 bIsRealtime을 바꾸지 않는다). 바뀌면 바뀜 처리기를 부른다.
    void SetViewportType(EditorViewportType type) noexcept;

    // 지금 보기 종류의 보기 모드다(원근·직교가 따로 기억한다 — UE PerspViewModeIndex·
    // OrthoViewModeIndex, 기본 둘 다 Lit, 레벨 viewport의 직교는 Unlit).
    render::RenderViewMode ViewMode() const noexcept override;
    // 지금 보기 종류의 보기 모드를 바꾼다(같으면 아무 일도 없다). 값이 렌더러 보기 모드 밖이면
    // InvalidArgument(바꾸지 않는다). 바뀌면 다시 그리고 바뀜 처리기를 부른다.
    // 시각화를 보이고 있었으면 그것도 끈다.
    Result<void> SetViewMode(render::RenderViewMode mode) noexcept override;

    // 직교 보기의 처음 보기 모드를 정한다. 화면을 보이기 전에 부른다(바뀜 처리기를 부르지 않는다).
    // 레벨 viewport가 Unlit을 준다(UE SLevelViewport OrthoViewModeIndex). 오류는 SetViewMode와
    // 같다.
    Result<void> SetInitialOrthoViewMode(render::RenderViewMode mode) noexcept;

    // 지금 보기 종류가 장면 대신 보이는 시각화다(Docs/Design/Polyte 6.5.4절 — 원근·직교가 따로
    // 기억한다, 기본 없음).
    const EditorViewportVisualization& Visualization() const noexcept override;
    // 지금 보기 종류의 시각화를 바꾼다(같으면 아무 일도 없다). 시각화는 조명한 장면 위에 그리므로
    // 보기 모드가 Lit이 된다(UE VMI_VisualizeNanite도 보기 모드 하나다). 없음을 주면 보기 모드는
    // 그대로다. 메뉴에 없는 값이면 InvalidArgument(바꾸지 않는다). 바뀌면 다시 그리고 바뀜 처리기를
    // 부른다.
    Result<void>
    SetVisualization(const EditorViewportVisualization& visualization) noexcept override;

    // 표시 항목이다(37.20절 — 원근과 직교가 함께 쓴다, 저장하지 않는다). 편집 view만 따른다.
    const EditorViewportShowFlags& ShowFlags() const noexcept override {
        return showFlags_;
    }

    // 표시 항목을 바꾼다(같으면 아무 일도 없다). 바뀌면 다시 그리고 바뀜 처리기를 부른다.
    void SetShowFlags(const EditorViewportShowFlags& flags) noexcept override;
    // 표시 항목과 바닥 격자를 기본값으로 돌린다.
    void UseDefaultShowFlags() noexcept override;

    // 노출 덮어쓰기다(렌더러 51.4.6절 PP1f5 — UE FEditorViewportClient::ExposureSettings, 기본 게임
    // 설정). 저장은 레벨 viewport가 한다.
    const EditorViewportExposure& Exposure() const noexcept {
        return exposure_;
    }

    // 노출 덮어쓰기를 바꾼다(같으면 아무 일도 없다). ev100이 유한하지 않거나
    // [EditorViewportMinFixedEv100, EditorViewportMaxFixedEv100] 밖이면 InvalidArgument(바꾸지
    // 않는다). 바뀌면 다시 그린다.
    Result<void> SetExposure(const EditorViewportExposure& exposure) noexcept;
    // 사용자가 노출을 정했음을 알린다(노출 토글, EV100 칸의 확정 — 끌기 중 값마다 부르지 않는다).
    // SetOnExposureCommitted 처리기를 부른다.
    void CommitExposure() noexcept;
    // 노출이 확정되면 부른다(레벨 viewport가 저장한다). 빈 처리기는 뗀다.
    void SetOnExposureCommitted(ExposureCommittedHandler&& handler) noexcept;

    // bounds(중심·반 크기, cm)에 카메라를 맞춘다(37.12절 4 — UE F, 직교 확대도 맞춘다). 다음
    // view는 cut이다. 유한하지 않은 값이면 InvalidArgument다(카메라 그대로).
    Result<void> FrameBox(const Vec3d& center, const Vec3d& extent) noexcept;

    // 카메라를 통째로 바꾸고 다시 그린다(보기 종류 포함). 다음 view는 cut이다. 오류:
    // EditorViewportNavigation::SetCamera와 같다(카메라 그대로).
    Result<void> SetCamera(const EditorViewportCamera& camera) noexcept;

    // 받고 있는 입력을 모두 놓는다: 마우스를 놓고, hook의 끌기는 지금 값으로 끝내고, 눌린 키와
    // 단추로 움직이던 카메라를 멈춘다. 초점은 그대로다. 보이는 것을 바꾸기 전에 부른다.
    //
    // 사용 예:
    //   view.StopInput();                  // 앞 World에서 끌던 gizmo가 여기서 끝난다
    //   (void)view.SetCamera(saved);
    void StopInput() noexcept;

    // 원근 화각(도)을 바꾸고 다시 그린다(툴바 Field of View — EditorViewportNavigation::
    // SetFieldOfView 규칙).
    Result<void> SetFieldOfView(double degrees) noexcept;

    // 보기 종류·보기 모드·Realtime이 바뀌면 부른다(툴바 콤보 글이 따라간다 — 37.12절 6).
    void SetOnViewChanged(ViewChangedHandler&& handler) noexcept;

    // 카메라가 바뀌면 부른다(보기 종류와 화각 포함). 입력과 프레임 타이머에서 부르므로 창 배치보다
    // 앞이다. viewport 위에 겹친 요소가 같은 프레임의 카메라로 자리를 잡는 데 쓴다(37.19절).
    void SetOnCameraChanged(ViewChangedHandler&& handler) noexcept;

    // 입력 hook을 건다(42.8절 2 STD251 — null이면 뗀다). hook은 요소보다 오래 살거나 부서지기 전에
    // null로 풀어야 한다. 받은 누름이 진행 중이면 그 누름을 잃음으로 끝낸 뒤 바꾼다.
    void SetInteraction(EditorViewportInteraction* interaction) noexcept;

    // 이 화면의 gizmo 모드다. 편집 모드가 화면마다 자기 손잡이를 보일지 정할 때 읽는다. hook이
    // 없거나 gizmo가 없는 화면이면 빈 값이다. 바꾸는 것은 EditorModeManager::TakeGizmoMode다.
    Optional<EditorViewportGizmoMode> GizmoMode() const noexcept;

    // 이 화면을 마지막으로 누른 사용자가 지금 누르고 있는 수정키다. 모드가 누름을 받은 동안 새로
    // 누른 키는 모드의 OnKey에 오지 않으므로, 포인터가 멈춘 프레임에는 이것을 읽는다.
    //
    // 사용 예(모드의 Tick):
    //   stroke.Tick(seconds, view.HeldModifiers().shift);
    EditorViewportModifiers HeldModifiers() const noexcept {
        return ModifiersOf(user_);
    }

    // 사각형 선택이 켜져 있는가다(끌기 문턱을 넘은 사각형 — 42.9절 2, 시험·진단).
    bool IsMarqueeActive() const noexcept {
        return marquee_ == MarqueeState::Active;
    }

    // 켜진 사각형의 두 끝이다(viewport 물리 픽셀, 누른 자리 → 지금 자리 — 꺼져 있으면 0).
    Vec2d MarqueeStart() const noexcept {
        return marqueeStart_;
    }

    Vec2d MarqueeEnd() const noexcept {
        return marqueeEnd_;
    }

    // 마지막 배치의 논리 픽셀당 물리 픽셀이다(gizmo 치수).
    float DpiScale() const noexcept {
        return dpiScale_;
    }

    // 마지막 배치의 물리 픽셀 크기다(STD198).
    IntVec2 PixelSize() const noexcept {
        return pixelSize_;
    }

    // 창 좌표 position(끌기 사건의 자리 등)이 놓인 출력 픽셀이다(왼쪽 위 0). viewport 밖이거나
    // 아직 배치하지 않았으면 빈 값이다.
    //
    // 사용 예(끌어 놓기):
    //   const Optional<IntVec2> pixel = view.PixelAt(event.pointer.position);
    Optional<IntVec2> PixelAt(Vec2 position) const noexcept;

    // 서비스에서 받은 렌더 타깃이다(없으면 NoUiTexture).
    ui::UiTextureId RenderTarget() const noexcept {
        return target_.Texture();
    }

    // 지금 World의 장면을 이번 배치 크기로 그려 둔 렌더 타깃이다. 화면에 보이는 그림이 있는가를
    // 따로 알아야 하는 쪽(프로젝트 썸네일)이 쓴다. 아직 그리지 않았거나, 그리던 World가 빠졌거나,
    // 크기를 맞추지 못했으면 NoUiTexture다.
    ui::UiTextureId ShownTarget() const noexcept {
        return sceneImage_ && target_.Fits(pixelSize_) ? target_.Texture() : ui::NoUiTexture;
    }

    // 지금 보는 시점이다(ActiveViewportExtension::camera).
    SceneViewCamera ShownCamera() const noexcept;

    // view를 채운다(렌더러 설정 → 카메라·크기·출력 — 37.11절 6). 서비스·타깃이 없거나 크기가
    // 0이거나 handle이 비었거나 다시 그릴 일이 없으면(NeedsRedraw 거짓) 거짓이다. 성공하면
    // frameIndex를 늘리고 cut을 소비한다.
    bool FillView(render::ViewDesc& view, render::ViewId id, bool editorView) noexcept;
    // 장면 프레임이 이 view를 그렸다 — 채운 때까지의 바뀜을 그린 것으로 적고 다시 그리기를
    // 건다(그린 창이 있어야 present가 있다).
    void NotifySceneFrame() noexcept;
    // 그리던 World가 빠졌다 — 다음 NotifySceneFrame까지 타깃과 축 표시를 그리지 않고 배경만
    // 그린다(37.13절 4 STD299 — 닫은 레벨의 마지막 그림이 안내 글 아래 남지 않게). 타깃은 쥔다.
    void DropSceneImage() noexcept;
    // 타깃에 지금 World의 장면이 그려져 있는가다.
    bool HasSceneImage() const noexcept {
        return sceneImage_;
    }

    // 장면이 바뀌었다 — Realtime이 꺼져 있어도 다음 장면 프레임에 다시 그린다(37.13절 4 바뀜 마커).
    void RequestRedraw() noexcept;
    // 다음 장면 프레임에 view를 낼 일이 있는가다(Realtime이거나 그린 뒤 바뀜이 있다). 창에 보이지
    // 않는 동안(뒤에 있는 탭 안)은 거짓이고 바뀜은 남아, 다시 보이면 그린다(43.4.4절 6).
    bool NeedsRedraw() const noexcept;
    // 다시 그리기 바뀜 수다(시험·진단 — 크기·보기 종류·보기 모드·Frame·Realtime·RequestRedraw가
    // 하나씩 센다, 카메라는 조작 revision이 따로 센다).
    uint64 RedrawChanges() const noexcept {
        return redraw_.Changes();
    }

    // 장면 프레임마다 늘어나는 view 번호다(시험·진단).
    uint32 FrameIndex() const noexcept {
        return frameIndex_;
    }

    // 타깃에 그린 장면 프레임 수다(시험·진단 — NotifySceneFrame이 센다). FrameIndex와 달리 거부된
    // 프레임은 세지 않는다.
    uint64 DrawnSceneFrames() const noexcept {
        return drawnSceneFrames_;
    }

    // 프레임 타이머를 쥐고 있는가다(시험 — Realtime이거나 조작이 Tick을 원할 때).
    bool HasFrameTimer() const noexcept {
        return static_cast<bool>(timer_);
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    // hook이 고른 커서다(카메라나 사각형을 끄는 중이면 기본).
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

private:
    // 사각형 선택 상태다(42.9절 2): 후보(왼쪽을 눌렀고 문턱 전) → 켜짐(문턱을 넘음).
    enum class MarqueeState : uint8 {
        None,
        Candidate,
        Active
    };

    // 버튼이 하나도 안 눌린 상태의 누름을 연다(클릭·끌기 판정의 시작).
    void OpenPress(EditorViewportButton button, const ui::PointerEvent& event) noexcept;
    // 누름과 사각형을 닫는다(켜진 사각형은 다시 칠한다).
    void ClosePress() noexcept;
    // 누를 때 수정키로 사각형 후보를 열 수 있는가다(원근 Ctrl+Alt, 직교는 늘).
    bool AllowsMarquee(const EditorViewportModifiers& modifiers) const noexcept;
    // 사각형 후보를 닫고 왼쪽 누름을 카메라 조작에 넘긴다(문턱 전에 다른 단추가 눌렸다).
    void HandMarqueeToCamera() noexcept;
    // viewport 물리 픽셀 자리를 [0, 크기 − 1]로 자른다.
    Vec2d ClampToViewport(const Vec2d& pixel) const noexcept;
    // 문턱 전 움직임을 쌓고, 넘으면 끌기로 바꾼다. 끌기가 되면 참이다.
    bool AccumulatePress(Vec2 delta) noexcept;
    Result<void> PaintMarquee(ui::PaintList& list, int32 layer) const noexcept;
    EditorViewportModifiers ModifiersOf(uint32 user) const noexcept;
    // 창 좌표 position의 hook 포인터다(viewport 물리 픽셀). 자기 창 자리를 모르면(배치 전 등) 빈
    // 값이다 — 그 사건은 hook에 넘기지 않는다.
    Optional<EditorViewportPointer> PointerOf(Vec2 position, uint32 user) const noexcept;
    // 키를 hook에 먼저 준다(51장 51.5절). hook이 받았으면 참이다.
    bool GiveKeyToInteraction(const ui::KeyEvent& key) noexcept;
    // hook이 쥔 키를 모두 뗌으로 끝낸다.
    void ReleaseInteractionKeys(uint32 user) noexcept;
    // hook이 받은 누름을 잃음으로 끝낸다(없으면 아무 일도 없다).
    void LoseInteractionPress() noexcept;
    // 지금 보기 종류의 보기 모드와 시각화다.
    EditorViewportDisplayMode& DisplayMode() noexcept {
        return navigation_.Camera().IsPerspective() ? perspectiveMode_ : orthoMode_;
    }

    const EditorViewportDisplayMode& DisplayMode() const noexcept {
        return navigation_.Camera().IsPerspective() ? perspectiveMode_ : orthoMode_;
    }

    void UpdateTimer() noexcept;
    void OnFrame(double delta) noexcept;
    // 지난번에 알린 뒤 카메라가 바뀌었으면 알린다.
    void NotifyCamera() noexcept;
    // 조작이 카메라를 바꿨으면 다시 그린다.
    void AfterInput(uint64 revision) noexcept;
    // 포인터를 따르는 시각화가 읽을 픽셀을 적는다. 그 시각화를 보이는 중이면 다시 그린다. 빈 값이면
    // 포인터가 떠났다.
    void TrackPointer(const Optional<EditorViewportPointer>& pointer) noexcept;
    // 그릴 바뀜을 세고 다시 그리기를 건다.
    void MarkChanged() noexcept;

    EditorViewportNavigation navigation_{};
    RealtimeChangedHandler onRealtimeChanged_{};
    ExposureCommittedHandler onExposureCommitted_{};
    ViewChangedHandler onViewChanged_{};
    ShowOptionChangedHandler onShowOptionChanged_{};
    ViewChangedHandler onCameraChanged_{};
    // 마지막으로 알린 카메라의 Revision이다.
    uint64 notifiedCamera_ = 0;
    // 원근과 직교의 보기 모드와 시각화다.
    EditorViewportDisplayMode perspectiveMode_{};
    EditorViewportDisplayMode orthoMode_{};
    EditorViewportShowFlags showFlags_ = EditorViewportShowFlags::EditorDefaults();
    EditorViewportExposure exposure_{};
    SharedPtr<ui::UiTimer> timer_{};
    SceneViewTarget target_;
    // 타깃에 지금 World의 장면이 그려졌다(NotifySceneFrame이 켜고 DropSceneImage가 끈다). 크기를
    // 바꾼 타깃은 같은 Step의 장면 프레임이 UI보다 먼저 그리므로(STD199) 끄지 않는다.
    bool sceneImage_ = false;
    IntVec2 pixelSize_{};
    // 포인터가 있는 viewport 픽셀이다. 밖이면 (−1, −1)이다.
    IntVec2 pointerPixel_{-1, -1};
    // 끌기 직전 포인터 자리(창 좌표 — 잠그지 않은 직교 끌기의 이동량)다.
    Vec2 lastPointer_{};
    // 마지막으로 누른 사용자다(프레임 Tick의 수정키).
    uint32 user_ = 0;
    uint32 frameIndex_ = 0;
    uint64 drawnSceneFrames_ = 0;
    // 다시 그리기 판정이다(37.13절 4).
    EditorViewportRedraw redraw_{};
    // 마지막으로 남긴 프레임 타이머 실패다(같은 오류가 이어지면 다시 남기지 않는다).
    ErrorCode reportedTimerFailure_ = ErrorCode::None;
    bool realtime_ = false;
    Optional<bool> realtimeOverride_;
    bool keepsDrawing_ = false;
    bool gridVisible_ = true;
    bool unlitOverride_ = false;
    bool volumeLightmapSamplesVisible_ = false;
    bool virtualTexturePrimitivesVisible_ = false;
    // 이번 끌기에서 커서 잠금을 요청했는가다(처음 Move에 한 번 — capture가 풀리면 지운다).
    bool cursorLocked_ = false;
    // 입력 hook과 그것이 받은 누름이 진행 중인가다.
    EditorViewportInteraction* interaction_ = nullptr;
    bool interactionPress_ = false;
    EditorViewportButton interactionButton_ = EditorViewportButton::Left;
    // hook이 누름을 받은 키다(뗌도 hook에 준다 — 자리 번호가 Key 값이다).
    bool interactionKeys_[input::KeyCount]{};
    // 카메라·사각형 누름이다(42.9절 2 — hook이 받은 누름은 따로 센다). 첫 단추·문턱 전 쌓인 움직임
    // (물리 픽셀)·끌기 여부·다른 단추가 끼었는가·왼쪽 더블클릭·연 때의 조작 revision이다.
    bool pressOpen_ = false;
    EditorViewportButton pressButton_ = EditorViewportButton::Left;
    Vec2 pressPending_{};
    bool pressDragging_ = false;
    bool pressMixed_ = false;
    bool pressDoubleClick_ = false;
    uint64 pressRevision_ = 0;
    MarqueeState marquee_ = MarqueeState::None;
    Vec2d marqueeStart_{};
    Vec2d marqueeEnd_{};
    float dpiScale_ = 1.0f;
};

} // namespace rocks::editor
