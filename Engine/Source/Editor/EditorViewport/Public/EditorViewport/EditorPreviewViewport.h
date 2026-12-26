#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui {

class CommandList;
class Frame;
class MenuAnchor;
class Overlay;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class EditorPreviewScene;
class EditorPreviewViewport;
class EditorPreviewViewportTool;
class EditorViewportView;
class MenuRegistry;
class SceneViewRegistry;
class ShellMenuToolBar;
class ShellSceneRendering;

// 미리보기 툴바의 메뉴 이름과 공용 묶음이다(EditorViewport 모듈이 등록한다). 에셋 편집기는 같은
// 메뉴에 자기 묶음을 더하고, 채우기 문맥의 EditorPreviewViewportContext로 자기 viewport인지 본다.
inline constexpr StringView EditorPreviewToolbarMenuName = "AssetEditor.PreviewToolbar";
inline constexpr StringView EditorPreviewToolbarViewSection = "View";
// View 뒤의 공용 묶음이다(Performance and Scalability · Settings). 편집기 묶음을 Show와 이 묶음
// 사이에 두려면 View 뒤에 더한다(MeshEditor 13.4절의 LOD).
inline constexpr StringView EditorPreviewToolbarSettingsSection = "Settings";

// 미리보기 툴바 채우기 문맥이다(viewport 멤버 — 툴바보다 오래 산다).
struct EditorPreviewViewportContext {
    // 채우기 문맥이 형식을 찾는 이름이다(MenuFillContext::Find).
    static constexpr StringView MenuContextName = "EditorPreviewViewportContext";

    EditorPreviewViewport* viewport = nullptr;
};

// 미리보기 가운데 안내 글의 종류다.
enum class EditorPreviewHint : uint8 {
    // 글이 없다(장면이 보인다).
    None,
    // 장면이 없거나 렌더 재료가 서지 않았다.
    Unavailable,
    // 대상 로드를 기다린다.
    Preparing,
    // SetProblem의 글이다.
    Problem
};

// 미리보기를 클릭한 자리에 있던 것이다. result는 처리기가 돌아올 때까지만 유효하다.
struct EditorPreviewPick {
    EditorViewportClick click{};
    // 요청한 출력 픽셀이다. result.origin에서 뺀 자리가 누른 칸이다.
    IntVec2 point{};
    const render::EditorPickResult& result;
};

// 미리보기 viewport 재료다. 모두 viewport보다 오래 산다.
struct EditorPreviewViewportArgs {
    // 셸 장면 렌더 서비스다. null이면(셸 밖) 안내 글만 보인다.
    ShellSceneRendering* scenes = nullptr;
    // 선택 — view 등록부다(시험). 비면 scenes의 것이다.
    SceneViewRegistry* views = nullptr;
    // 선택 — 셸 명령 등록부다. 없으면 단축키와 툴바 명령이 빠진다.
    EditorCommands* commands = nullptr;
    // 선택 — 셸 메뉴 등록부다. 없으면 툴바가 없다.
    MenuRegistry* menus = nullptr;
    // 처음 카메라 방향(도)이다. 기본값은 UE USceneThumbnailInfo의 궤도 −11.25·−157.5다(48.4절 4).
    // 궤도 yaw는 물체를 돌리는 각이라 카메라 yaw는 90 − 궤도 yaw다.
    double initialPitch = -11.25;
    double initialYaw = -112.5;
};

// 에셋 편집기의 미리보기 viewport다(Docs/Design/RocksStrata 48.4절 4 — UE SEditorViewport +
// FAdvancedPreviewScene viewport client). 장면(EditorPreviewScene) 하나를 그리고 카메라 조작,
// F(대상 맞추기), K·L 왼쪽 끌기(하늘·빛 회전), 툴바와 안내 글을 붙인다.
//
// 대상 맞추기: 쓰는 쪽은 대상 경계를 답하는 함수를 준다. RequestFrame 뒤 경계가 나오는 첫 장면
// 프레임에 바닥과 카메라를 맞춘다. 로드가 끝나기 전에는 빈 값이라 안내 글이 남고, 끝난 프레임에
// 한 번 맞춘다(시간으로 기다리지 않는다).
//
// 고르기: 쓰는 쪽이 SetOnPick을 걸면 왼쪽·오른쪽 클릭마다 렌더러에 그 자리의 물체를 묻고, 답을 다음
// 프레임들 가운데 하나에서 준다. 마지막 클릭의 답만 온다.
//
// 사용 예(정적 메시 편집기):
//   auto viewport = SharedPtr<EditorPreviewViewport>::TryMake(allocator, allocator, shaper, args);
//   viewport.Value()->SetTargetBounds(TargetBounds::CreateLambda(
//       [this]() noexcept { return MeshBounds(); }));   // 로드 전이면 빈 값
//   (void)viewport.Value()->Initialize();
//   viewport.Value()->SetScene(scene.Get());
//   ...창을 닫을 때(장면보다 먼저)...
//   viewport.Value()->SetScene(nullptr);
//
// 수명: 장면은 SetScene(nullptr)이나 viewport 소멸까지 산다. 스레드: UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API EditorPreviewViewport final : public ui::Element,
                                                             public SceneViewProvider,
                                                             private EditorViewportInteraction {
    ROCKS_UI_ELEMENT(EditorPreviewViewport, Element)

public:
    // 대상의 World 경계다. 아직 모르면 빈 값이다.
    using TargetBounds = Delegate<Optional<Box<double>>()>;
    // F를 먼저 받는 처리기다. 스스로 처리했으면 참이다.
    using FocusHandler = Delegate<bool()>;
    // 클릭의 답을 받는 처리기다.
    using PickHandler = Delegate<void(const EditorPreviewPick&)>;
    // 문맥 메뉴를 만드는 함수다. 받은 anchor를 메뉴의 root와 owner로 쓴다.
    using ContextMenuFactory = Delegate<Result<SharedPtr<ui::Element>>(ui::MenuAnchor&)>;
    // K·L 끌기의 회전 속도(도/물리 픽셀)다(UE ViewportSkyRotationInteraction 0.22).
    static constexpr double RigDegreesPerPixel = 0.22;

    EditorPreviewViewport(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                          const EditorPreviewViewportArgs& args) noexcept;
    ~EditorPreviewViewport() noexcept override;

    // 안의 요소와 명령 목록을 짓는다(한 번). 오류: 셰이퍼가 null InvalidArgument, 두 번째 호출
    // AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;

    // 그릴 장면을 바꾼다(null이면 뗀다 — 마지막 그림도 지운다). 새 장면은 대상 맞추기를 기다린다.
    void SetScene(EditorPreviewScene* scene) noexcept;

    EditorPreviewScene* Scene() const noexcept {
        return scene_;
    }

    // 창의 요소 트리에 있는가다. 가린 탭은 트리에서 빠지므로 거짓이고, 그동안 장면을 그리지
    // 않는다(STD308).
    bool IsOnScreen() const noexcept;

    void SetTargetBounds(TargetBounds&& bounds) noexcept;
    // 바닥과 하늘을 맞출 경계다. 천처럼 움직이는 대상은 기준 자세의 경계를 준다. F가 카메라만 지금
    // 모습에 맞추고 바닥은 옮기지 않는다. 비우거나 빈 값을 답하면 대상 경계를 쓴다.
    void SetStageBounds(TargetBounds&& bounds) noexcept;
    // F(EditorViewportFrameSelectedCommand)가 대상 맞추기 전에 묻는다. 참이면 대상을 맞추지 않는다.
    // 비우면 늘 대상을 맞춘다. 장면이 없으면 묻지 않는다.
    void SetOnFocus(FocusHandler&& handler) noexcept;
    // 클릭한 자리를 고르기 시작한다. 비우면 클릭을 렌더러에 묻지 않고, 기다리던 답도 버린다.
    //
    // - 답이 오기 전에 다시 클릭하면 앞 클릭의 답은 버린다. 장면을 바꿔도 버린다.
    // - 렌더러가 거부했거나 답을 잃은 클릭은 없던 일이다(처리기를 부르지 않는다).
    // - 도구가 BlocksPicking이면 묻지 않는다.
    //
    // 사용 예:
    //   viewport->SetOnPick(EditorPreviewViewport::PickHandler::CreateLambda(
    //       [this](const EditorPreviewPick& pick) noexcept { SelectUnder(pick); }));
    void SetOnPick(PickHandler&& handler) noexcept;

    // 클릭의 답을 기다리는가다(시험).
    bool IsPickPending() const noexcept {
        return pickState_ != PickState::None;
    }

    // 클릭한 자리에 문맥 메뉴를 연다. 열려 있으면 닫고 다시 연다. makeMenu는 이 호출 안에서만
    // 부른다. 메뉴가 부르는 대상이 부서지기 전에 CloseContextMenu로 닫는다.
    //
    // 고르기의 답은 클릭 몇 프레임 뒤에 온다. 그때 viewport에서 단추를 누르고 있으면 열지
    // 않는다(카메라 끌기를 끊지 않는다). 오류: makeMenu가 비었음 InvalidArgument, Initialize
    // 전이거나 화면에 없음 NotReady, 누르는 중 Busy, makeMenu의 오류.
    //
    // 사용 예(고르기 처리기 안에서):
    //   auto opened = viewport->OpenContextMenu(
    //       pick.click, EditorPreviewViewport::ContextMenuFactory::CreateLambda(
    //                       [this](ui::MenuAnchor& root) noexcept { return MakeMenu(root); }));
    Result<void> OpenContextMenu(const EditorViewportClick& click,
                                 const ContextMenuFactory& makeMenu) noexcept;
    // 문맥 메뉴를 닫는다(닫혀 있으면 아무것도 하지 않는다).
    void CloseContextMenu() noexcept;
    // 열린 문맥 메뉴의 내용이다(닫혀 있으면 null — 시험·self-test).
    ui::Element* ContextMenu() const noexcept;

    // 다음에 경계를 알게 되는 장면 프레임에 바닥과 카메라를 맞춘다.
    void RequestFrame() noexcept;

    // 맞추기를 기다리는가다(대상 준비 중 — 안내 글이 보인다).
    bool IsFramePending() const noexcept {
        return framePending_;
    }

    // 장면을 보일 수 없는 까닭을 보인다(예: 대상 로드 실패). 빈 글이면 지운다.
    void SetProblem(Text&& problem) noexcept;

    // 장면은 보이지만 알릴 것이 있을 때 왼쪽 아래에 보이는 글이다(예: 마지막 변경을 보이지 못해
    // 앞의 모습이다). 빈 글이면 지운다. 가운데 안내 글이 있는 동안은 숨는다.
    void SetNotice(Text&& notice) noexcept;
    // 장면은 그려지지만 보여 줄 것(머티리얼 셰이더 등)이 아직 준비 중인가다. 참이면 앞 그림이
    // 있어도 "Preparing preview..."를 보인다. 기본은 거짓이다.
    void SetPreparing(bool preparing) noexcept;

    // 알림 글이 지금 보이는가다(시험·진단).
    bool IsNoticeShown() const noexcept;

    // 다음 프레임에 툴바를 다시 짓는다(에셋 편집기가 더한 묶음의 글·아이콘·켜짐이 바뀐 뒤 —
    // 머티리얼 미리보기의 도형 아이콘, 메시 미리보기의 LOD). 아직 툴바가 없으면 무동작이다(지을 때
    // 지금 값을 읽는다).
    void RefreshToolBar() noexcept;

    // 가운데 보이는 안내 글의 종류다(시험·진단).
    EditorPreviewHint Hint() const noexcept {
        return hintShown_;
    }

    // 마지막 장면 프레임에 이 화면이 실은 격자 선 수다(시험·진단 — 다른 장면의 선은 세지 않는다).
    uint64 LastGridLines() const noexcept {
        return lastGridLines_;
    }

    EditorViewportView& View() const noexcept {
        return *view_;
    }

    // 도구를 바꾼다(null이면 뗀다). 빌린 포인터라 도구가 부서지기 전에 뗀다. 앞 도구가 왼쪽 누름을
    // 받은 채면 그 누름을 잃었다고 알린다. 다시 그리기를 요청한다.
    void SetTool(EditorPreviewViewportTool* tool) noexcept;

    EditorPreviewViewportTool* Tool() const noexcept {
        return tool_;
    }

    // 그림 위에 놓을 요소다(null이면 뗀다). 그림과 같은 자리와 크기로 놓이고, 안내 글과 문맥 메뉴가
    // 그 위에 온다. 마우스를 받지 않는 요소를 준다(ui::Visibility::HitTestInvisible). 오류:
    // Initialize 전이면 NotReady, 자식 더하기의 오류(앞 요소는 떼어진 채다).
    //
    // 사용 예(정적 메시 편집기의 메시 통계):
    //   (void)viewport->SetOverlay(statistics);
    //   ...
    //   (void)viewport->SetOverlay({});   // 요소가 읽는 것이 부서지기 전에
    Result<void> SetOverlay(const SharedPtr<ui::Element>& overlay) noexcept;

    // Show 메뉴의 공용 묶음 앞에 채울 함수다(BeginSection부터 채운다). 메뉴를 열 때마다 부른다.
    // 비우면 공용 묶음만 있다. 부르는 대상이 부서지기 전에 비운다.
    void SetShowMenu(ui::MenuFill&& fill) noexcept;

    // 명령 목록이다(셸 명령이 없으면 null). 에셋 편집기는 AssetEditorContent::elementCommands로
    // 넘길 수 있다.
    const ui::CommandList* Commands() const noexcept;

    const EditorViewportToolbarTarget& ToolbarTarget() const noexcept {
        return toolbarTarget_;
    }

    // --- ui::Element ---
    Vec2 ComputeDesiredSize(float layoutScale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

    // --- SceneViewProvider ---
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override;
    void OnSceneViewDrawn() noexcept override;
    void OnSceneChanged() noexcept override;
    Result<void> DrawSceneViewElements(const render::ViewDesc& view,
                                       SceneViewElements& out) noexcept override;
    Result<void> CollectEditorPicks(const render::ViewDesc& view,
                                    Array<render::EditorPickRequest>& out) noexcept override;
    void OnEditorPickResult(const render::EditorPickResult& result) noexcept override;
    void OnEditorPickResultLost() noexcept override;

private:
    // 마지막 클릭의 요청이 어디까지 갔는가다.
    enum class PickState : uint8 {
        None,
        // 아직 프레임에 싣지 않았다.
        Waiting,
        // 프레임에 실었다. 그 프레임이 받아들여지지 않으면 다시 싣는다.
        Loaded,
        // 실은 프레임이 받아들여졌다. 답을 기다린다.
        Sent
    };

    // 끌고 있는 조명 부품이다.
    enum class RigDrag : uint8 {
        None,
        Sky,
        Light
    };

    // --- EditorViewportInteraction --- (왼쪽 누름만 K·L 조명 끌기, 도구 차례로 받는다)
    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnOtherButtonDown(EditorViewportButton button) noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    Optional<input::MouseCursor>
    Cursor(const EditorViewportPointer& pointer) const noexcept override;
    void OnClick(const EditorViewportClick& click) noexcept override;
    void OnMarquee(const EditorViewportMarquee& marquee) noexcept override;
    void OnViewFocusLost() noexcept override;

    Result<void> BuildCommands() noexcept;
    void BuildToolBar() noexcept;
    void RequestPick(const EditorViewportClick& click) noexcept;
    bool CanPick() const noexcept;
    // 경계를 알면 바닥과 카메라를 맞춘다. 맞췄으면 참이다.
    bool TryFrame() noexcept;
    // 지금 상태의 안내 글 종류다.
    EditorPreviewHint CurrentHint() const noexcept;
    void UpdateHint() noexcept;
    void UpdateNoticeVisibility() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    EditorPreviewViewportArgs args_;
    SceneViewRegistry* views_ = nullptr;
    EditorPreviewScene* scene_ = nullptr;
    TargetBounds targetBounds_{};
    TargetBounds stageBounds_{};
    FocusHandler onFocus_{};
    PickHandler onPick_{};
    Text problem_{};
    bool isPreparing_ = false;
    SharedPtr<EditorViewportView> view_{};
    SharedPtr<ui::Element> overlay_{};
    SharedPtr<ui::Overlay> toolBarHost_{};
    SharedPtr<ui::TextLabel> hint_{};
    // 그림의 왼쪽 위에 놓인 크기 없는 anchor다.
    SharedPtr<ui::MenuAnchor> contextMenu_{};
    SharedPtr<ui::Frame> noticeBox_{};
    SharedPtr<ui::TextLabel> noticeLabel_{};
    SharedPtr<ui::CommandList> commands_{};
    ui::MenuFill showMenu_{};
    EditorViewportToolbarTarget toolbarTarget_{};
    EditorPreviewViewportContext toolbarContext_{};
    // 툴바는 문맥·대상보다 나중에 선언해 먼저 부순다.
    UniquePtr<ShellMenuToolBar> toolBar_;
    SceneViewRegistration registration_{};
    EditorPreviewHint hintShown_ = EditorPreviewHint::None;
    uint64 lastGridLines_ = 0;
    bool hasNotice_ = false;
    bool toolBarTried_ = false;
    bool initialized_ = false;
    bool framePending_ = false;
    bool skyKeyDown_ = false;
    bool lightKeyDown_ = false;
    RigDrag drag_ = RigDrag::None;
    EditorPreviewViewportTool* tool_ = nullptr;
    // 지금 왼쪽 누름을 도구가 받았다.
    bool toolPress_ = false;
    Vec2d dragPixel_{};
    PickState pickState_ = PickState::None;
    // 마지막 요청의 번호다. 되돌리지 않으므로 버린 요청의 늦은 답과 섞이지 않는다.
    uint64 pickRequest_ = 0;
    EditorViewportClick pickClick_{};
    IntVec2 pickPoint_{};
};

} // namespace rocks::editor
