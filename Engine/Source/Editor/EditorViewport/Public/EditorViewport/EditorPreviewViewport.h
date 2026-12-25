#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>
#include <EditorViewport/EditorPreviewAlert.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/KeyEvent.h>

namespace rocks::ui {

class CommandList;
class Frame;
class Overlay;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class EditorPreviewScene;
class EditorPreviewViewport;
class EditorViewportModuleApi;
class EditorViewportView;
class MenuRegistry;
class PreviewAlertStrip;
class SceneViewRegistry;
class ShellMenuToolBar;
class ShellSceneRendering;
struct AssetPreviewSettings;
struct PreviewRigState;

// 미리보기 툴바의 메뉴 이름과 공용 묶음이다(EditorViewport 모듈이 등록한다). 에셋 편집기는 같은
// 메뉴에 자기 묶음을 더하고, 채우기 문맥의 EditorPreviewViewportContext로 자기 viewport인지 본다.
inline constexpr StringView EditorPreviewToolbarMenuName = "AssetEditor.PreviewToolbar";
inline constexpr StringView EditorPreviewToolbarViewSection = "View";
// View 뒤의 공용 묶음이다(Performance and Scalability · 프로필 메뉴 · Settings). 편집기 묶음을
// Show와 이 묶음 사이에 두려면 View 뒤에 더한다(MeshEditor 13.4절의 LOD).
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
    // 선택 — viewport에서 바꾼 조명(방향광·하늘 회전, 배경·바닥 보이기)을 고른 프로필에 저장할
    // 모듈이다. 장면이 설정을 따라갈 때(EditorPreviewScene::FollowSettings)만 저장한다. 없으면 이
    // 창에만 남는다.
    EditorViewportModuleApi* profiles = nullptr;
};

// 미리보기에 끌어 놓는 에셋을 받는 함수 둘이다. 셸 UI 스레드에서 부른다.
struct EditorPreviewAssetDrop {
    // 그 에셋을 받을 수 있는가다.
    Delegate<bool(const AssetDragItem&)> accepts{};
    // 놓은 에셋이다(accepts가 참인 첫 항목).
    Delegate<void(const AssetDragItem&)> drop{};
};

// 에셋 편집기의 미리보기 viewport다(Docs/Design/RocksStrata 48.4절 4 — UE SEditorViewport +
// FAdvancedPreviewScene viewport client). 장면(EditorPreviewScene) 하나를 그리고 카메라 조작,
// F(대상 맞추기), K·L 끌기(하늘·빛 회전 — 어느 단추든), I·O·P(배경·바닥·후처리),
// Alt+Shift+아래·위(다음·앞 프로필), 에셋 끌어 놓기, 툴바와 안내 글을 붙인다.
//
// 대상 맞추기: 쓰는 쪽은 대상 경계를 답하는 함수를 준다. RequestFrame 뒤 경계가 나오는 첫 장면
// 프레임에 바닥과 카메라를 맞춘다. 로드가 끝나기 전에는 빈 값이라 안내 글이 남고, 끝난 프레임에
// 한 번 맞춘다(시간으로 기다리지 않는다).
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

    // Asset Browser에서 끌어 놓은 에셋을 받는다. 받지 않으려면 빈 값을 준다.
    //
    // 사용 예(머티리얼 편집기 — 놓은 메시에 머티리얼을 입힌다):
    //   viewport->SetAssetDrop(
    //       {.accepts = Delegate<bool(const AssetDragItem&)>::CreateLambda(
    //            [](const AssetDragItem& item) noexcept { return IsMesh(item.type); }),
    //        .drop = Delegate<void(const AssetDragItem&)>::CreateLambda(
    //            [this](const AssetDragItem& item) noexcept { ShowMesh(item.asset); })});
    void SetAssetDrop(EditorPreviewAssetDrop&& drop) noexcept;

    // 툴바의 프로필 메뉴가 "Preview Scene Settings..."에서 부를 함수다(그 설정 탭을 여는 창이 준다
    // — ConnectPreviewSceneTab). 비면 그 줄이 없다.
    void SetOpenSettings(Delegate<void()>&& open) noexcept;

    bool CanOpenSettings() const noexcept {
        return openSettings_.IsBound();
    }

    void OpenSettings() noexcept;

    // 장면이 따라가는 미리보기 설정이다(따라가지 않으면 null, 다음 설정 갱신까지 유효하다).
    const AssetPreviewSettings* ProfileSettings() const noexcept;
    // 프로필을 고를 수 있는가다(저장할 모듈이 있고 장면이 설정을 따라간다).
    bool CanSelectProfile() const noexcept;
    // 프로필을 고른다. 열린 미리보기가 모두 바뀐다. 실패는 Warning이다.
    void SelectProfile(usize index) noexcept;

    void SetTargetBounds(TargetBounds&& bounds) noexcept;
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
    // 오른쪽 아래에 보이는 글이다(예: 머티리얼의 셰이더 수). 규칙은 SetNotice와 같다. 두 글이 한
    // 줄에 들어가지 않으면 알림 글이 한 줄 위로 간다.
    void SetCornerText(Text&& text) noexcept;
    // 툴바 아래에 가로로 긴 띠를 두고 글을 가운데에 쓴다(예: 머티리얼 대신 보이는 노드의 이름). 이
    // 화면이 무엇을 보이는지 알리는 글이라 안내 글이 있어도 남는다. 빈 글이면 지운다.
    void SetBanner(Text&& text) noexcept;
    // 띠 아래에 고칠 것을 알리는 경고 띠를 둔다(예: 머티리얼 인스턴스의 셰이더 오류). SetBanner의
    // 글처럼 안내 글이 있어도 남는다. message가 비면 지운다.
    void SetAlert(EditorPreviewAlert&& alert) noexcept;
    // 장면은 그려지지만 보여 줄 것(머티리얼 셰이더 등)이 아직 준비 중인가다. 참이면 앞 그림이
    // 있어도 "Preparing preview..."를 보인다. 기본은 거짓이다.
    void SetPreparing(bool preparing) noexcept;

    // 3D 장면 대신 보일 다른 화면과 그 툴바를 끼운다(48.4절 4 — UE FMaterialEditor가 UI 머티리얼에
    // 다른 viewport를 보이는 자리). 처음에는 숨어 있고 ShowReplacement가 바꿔 보인다. 둘 다
    // null이면 뺀다(3D로 돌아간다). 오류: 하나만 null InvalidArgument, Initialize 전 NotReady, 할당
    // 실패.
    //
    // 사용 예(머티리얼 편집기의 평면 화면):
    //   (void)viewport->SetReplacement(flat->View(), flat->ToolBar().Root());
    //   viewport->ShowReplacement(domain == MaterialDomain::UserInterface);
    Result<void> SetReplacement(SharedPtr<ui::Element> view,
                                SharedPtr<ui::Element> toolBar) noexcept;
    // 끼운 화면을 보이거나 3D로 돌아간다. 보이는 동안 장면을 그리지 않고 viewport의 단축키와 에셋
    // 끌어 놓기를 받지 않는다. 안내 글, 알림 글, 띠는 두 화면이 함께 쓴다. 끼운 것이 없으면
    // 무동작이다.
    void ShowReplacement(bool isShown) noexcept;

    bool IsReplacementShown() const noexcept {
        return isReplaced_;
    }

    // 알림 글이 지금 보이는가다(시험·진단).
    bool IsNoticeShown() const noexcept;
    bool IsCornerTextShown() const noexcept;
    bool IsBannerShown() const noexcept;
    bool IsAlertShown() const noexcept;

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

    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;

    // --- SceneViewProvider ---
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override;
    void OnSceneViewDrawn() noexcept override;
    void OnSceneChanged() noexcept override;
    Result<void> DrawSceneViewElements(const render::ViewDesc& view,
                                       SceneViewElements& out) noexcept override;

private:
    // 끌고 있는 조명 부품이다.
    enum class RigDrag : uint8 {
        None,
        Sky,
        Light
    };

    // --- EditorViewportInteraction --- (K·L이 눌려 있을 때만 누름을 받는다)
    bool OnLeftDown(const EditorViewportPointer& pointer) noexcept override;
    bool OnOtherDown(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftUp(const EditorViewportPointer& pointer) noexcept override;
    void OnLeftLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnViewFocusLost() noexcept override;

    // 조명 끌기를 끝낸다. 돌렸으면 프로필에 저장한다.
    void EndRigDrag() noexcept;
    // step만큼 뒤의 프로필을 고른다. 끝을 넘으면 반대쪽 끝이다.
    void StepProfile(int32 step) noexcept;
    // rig를 고른 프로필에 저장한다.
    void StoreRig(const PreviewRigState& rig) noexcept;
    // 고른 프로필에 저장된 조명 상태다. 장면이 설정을 따르지 않거나 프로필이 없으면 빈 값이다. 바꾼
    // 값만 덮어써 StoreRig에 준다(장면의 다른 값은 프로필과 다를 수 있다).
    Optional<PreviewRigState> StoredRig() const noexcept;
    Result<void> AppendLightArrow(SceneViewElements& out) const noexcept;
    // 끄는 에셋 가운데 받을 수 있는 첫 항목이다(없으면 null).
    const AssetDragItem* AcceptedItem(const AssetDragOperation& operation) const noexcept;

    Result<void> BuildCommands() noexcept;
    // 배경·바닥·후처리와 프로필 넘기기 명령을 넣는다.
    Result<void> MapSceneCommands(ui::CommandList& list) noexcept;
    void BuildToolBar() noexcept;
    // 경계를 알면 바닥과 카메라를 맞춘다. 맞췄으면 참이다.
    bool TryFrame() noexcept;
    // 지금 상태의 안내 글 종류다.
    EditorPreviewHint CurrentHint() const noexcept;
    void UpdateHint() noexcept;
    // 아래쪽 모서리의 글 상자 하나다.
    struct CornerBox {
        SharedPtr<ui::Frame> box{};
        SharedPtr<ui::TextLabel> label{};
        bool hasText = false;
    };

    Result<void> BuildCornerBox(CornerBox& corner) noexcept;
    void SetCorner(CornerBox& corner, Text&& text) noexcept;
    void UpdateCornerVisibility(CornerBox& corner) noexcept;
    Result<void> BuildBanner() noexcept;
    Result<void> BuildAlert() noexcept;
    // 보이는 띠들을 툴바 아래에 차례로 놓고 그 아래 끝을 준다.
    Result<float> ArrangeStrips(const ui::Geometry& geometry, float top) noexcept;
    // 보이는 두 상자를 top 아래에 놓는다.
    Result<void> ArrangeCorners(const ui::Geometry& geometry, float top) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    EditorPreviewViewportArgs args_;
    SceneViewRegistry* views_ = nullptr;
    EditorPreviewScene* scene_ = nullptr;
    TargetBounds targetBounds_{};
    Text problem_{};
    bool isPreparing_ = false;
    SharedPtr<EditorViewportView> view_{};
    SharedPtr<ui::Overlay> toolBarHost_{};
    // 3D 장면 대신 보일 화면과 툴바다(없으면 null).
    SharedPtr<ui::Element> replacement_{};
    SharedPtr<ui::Element> replacementBar_{};
    bool isReplaced_ = false;
    SharedPtr<ui::TextLabel> hint_{};
    CornerBox notice_{};
    CornerBox cornerText_{};
    SharedPtr<ui::Frame> banner_{};
    SharedPtr<ui::TextLabel> bannerLabel_{};
    UniquePtr<PreviewAlertStrip> alert_;
    SharedPtr<ui::CommandList> commands_{};
    EditorViewportToolbarTarget toolbarTarget_{};
    EditorPreviewViewportContext toolbarContext_{};
    // 툴바는 문맥·대상보다 나중에 선언해 먼저 부순다.
    UniquePtr<ShellMenuToolBar> toolBar_;
    SceneViewRegistration registration_{};
    EditorPreviewHint hintShown_ = EditorPreviewHint::None;
    uint64 lastGridLines_ = 0;
    bool toolBarTried_ = false;
    bool initialized_ = false;
    bool framePending_ = false;
    bool skyKeyDown_ = false;
    bool lightKeyDown_ = false;
    RigDrag drag_ = RigDrag::None;
    // 이번 조명 끌기에서 돌렸는가다.
    bool dragTurned_ = false;
    Vec2d dragPixel_{};
    // 툴바에 보인 장면 설정의 번호다.
    uint64 shownSettings_ = 0;
    Delegate<void()> openSettings_{};
    EditorPreviewAssetDrop assetDrop_{};
    EditorDropHint dropHint_{};
};

} // namespace rocks::editor
