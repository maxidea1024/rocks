#pragma once

#include "MeshDrawSource.h"
#include "MeshEdgePicking.h"
#include "StaticMeshGizmo.h"
#include "StaticMeshOverlay.h"
#include "StaticMeshShapes.h"
#include "StaticMeshViewState.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorViewport/EditorPreviewViewportTool.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class CommandList;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class CollisionViewState;
class EditCommands;
class EditDocument;
class EditorPreviewViewport;
class EditorViewportGizmoGuideView;
class EditorViewportProjection;
class MeshCollisionEditing;
class MeshPreviewState;
class MeshSocketEditing;
class SocketViewState;
struct EditorPreviewPick;

// 한 프레임에 그리는 선의 상한이다. 렌더러가 view마다 받는 단순 요소의 정점 수(1 << 20) 안이다.
inline constexpr usize StaticMeshMaxLines = 400'000;
// UV 상자에 그리는 변의 상한이다.
inline constexpr usize StaticMeshMaxUvEdges = 200'000;

// 정적 메시 viewport의 도구다(Docs/Design/MeshEditor 16.6절 — UE FStaticMeshEditorViewportClient):
// 소켓과 충돌, 법선 같은 보기를 그리고, 클릭으로 소켓·충돌 형상·변을 고르고, 고른 것의 gizmo를
// 움직이고(16.7절), F와 편집 키를 받고, 화면 글과 UV 상자를 채운다. 정적 메시 창이 하나를 갖는다.
// UI 스레드 전용이다.
//
// 사용 예(정적 메시 창):
//   viewTool_->Start({.document = document, .commands = commands, .mesh = mesh,
//                     .viewport = preview_->Viewport().Get(), .shaper = shaper,
//                     .source = Move(reader), .preview = &previewState_,
//                     .sockets = &sockets_->Editing(), ...});
//   ...소켓·충돌 도구와 미리보기를 놓기 전에...
//   viewTool_->Release();
class StaticMeshViewTool final : public EditorPreviewViewportTool, private DocumentListener {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        EditorPreviewViewport* viewport = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        UniquePtr<MeshDrawSource> source{};
        const MeshPreviewState* preview = nullptr;
        MeshSocketEditing* sockets = nullptr;
        // 선택 — 충돌 도구가 없으면 형상은 보이지 않는다.
        MeshCollisionEditing* collision = nullptr;
        // 선택 — viewport에 초점이 있을 때 키를 받는 공용 편집 명령이다.
        SharedPtr<ui::CommandList> editCommands{};
    };

    explicit StaticMeshViewTool(Allocator& allocator) noexcept;
    ~StaticMeshViewTool() noexcept override;

    // viewport의 도구가 되고 화면 글을 얹는다. 오류: 재료가 모자람 InvalidArgument, 두 번
    // AlreadyExists, 할당·듣기의 실패(아무것도 걸리지 않는다).
    Result<void> Start(StartArgs&& args) noexcept;
    // viewport에서 빠지고 빌린 것을 모두 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    StaticMeshViewState& Views() noexcept {
        return views_;
    }

    const StaticMeshViewState& Views() const noexcept {
        return views_;
    }

    // 단순 충돌 보기다(충돌 도구가 없으면 거짓이고 바꿀 수 없다).
    bool HasCollision() const noexcept {
        return collision_ != nullptr;
    }
    bool IsCollisionShown() const noexcept;
    void ToggleCollision() noexcept;

    // 지금 그리는 메시다(그리는 것이 없으면 빈 값).
    Optional<MeshDrawInfo> DrawInfo() const noexcept;
    // 지금 그리는 LOD의 UV 채널 수다(그리는 메시가 없으면 0).
    uint32 UvChannelCount() const noexcept;

    Span<const MeshEdge> SelectedEdges() const noexcept {
        return edges_.Edges();
    }

    // 화면 글이다(Start 전에는 null — 시험·self-test).
    const SharedPtr<StaticMeshOverlay>& Overlay() const noexcept {
        return overlay_;
    }

    StaticMeshGizmo& Gizmo() noexcept {
        return gizmo_;
    }

    // 끌기 가이드다(Start 전에는 null — 시험).
    const SharedPtr<EditorViewportGizmoGuideView>& Guide() const noexcept {
        return guide_;
    }

    // --- EditorPreviewViewportTool ---
    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;
    bool OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    EditorViewportGizmoModes* GizmoModes() noexcept override {
        return &gizmo_;
    }

    // --- EditorViewportInteraction --- (gizmo가 잡지 않은 누름은 카메라의 것이다)
    bool OnPress(const EditorViewportPointer& pointer) noexcept override {
        return gizmo_.OnPress(pointer);
    }
    void OnDrag(const EditorViewportPointer& pointer) noexcept override {
        gizmo_.OnDrag(pointer);
    }
    void OnRelease(const EditorViewportPointer& pointer) noexcept override {
        gizmo_.OnRelease(pointer);
    }
    void OnPressLost() noexcept override {
        gizmo_.OnPressLost();
    }
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override {
        gizmo_.OnHover(pointer);
    }
    void OnClick(const EditorViewportClick& click) noexcept override;

private:
    // 클릭한 순간의 광선과 문서다. 답은 몇 프레임 뒤에 온다.
    struct PendingClick {
        uint64 revision = 0;
        MeshDrawKey mesh{};
        MeshEdgePickRay ray{};
    };

    // 한 프레임에 더 그릴 수 있는 선과, 그리지 못한 것들이다.
    struct Budget {
        usize lines = StaticMeshMaxLines;
        uint32 skipped = 0;

        // count개를 그릴 수 있으면 상한에서 뺀다. 아니면 layer를 적고 거짓이다.
        bool Take(StaticMeshLayer layer, usize count) noexcept;
    };

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    void Redraw() noexcept;
    // 소켓 목록이나 고른 소켓이 바뀌었다.
    void OnSocketsChanged() noexcept;
    void OnCollisionChanged() noexcept;
    // 화면 글과 가이드를 viewport에 얹는다.
    Result<void> MountOverlay() noexcept;
    // 클릭한 정점이 고른 소켓의 자리가 되는지다.
    bool SnapsToVertices() const noexcept;

    // 그리는 메시가 바뀌었으면 푼 사본과 고른 변을 버린다.
    void FollowMesh(const Optional<MeshDrawInfo>& info) noexcept;
    // 그리는 LOD를 풀어 둔다. 읽지 못하면 Warning을 한 번 남기고 거짓이다.
    bool ReadyGeometry() noexcept;
    bool ReadyComplexLines() noexcept;

    Result<void> DrawSockets(SceneViewElements& out, Budget& budget) const noexcept;
    Result<void> DrawSimpleCollision(SceneViewElements& out, Budget& budget) const noexcept;
    Result<void> DrawComplexCollision(SceneViewElements& out, Budget& budget) const noexcept;
    Result<void> DrawSelectedEdges(SceneViewElements& out, Budget& budget) const noexcept;
    Result<void> DrawBasis(SceneViewElements& out, Budget& budget) const noexcept;
    Result<void> DrawVertices(SceneViewElements& out, Budget& budget) const noexcept;
    Result<void> DrawBounds(const MeshDrawInfo& info, SceneViewElements& out) const noexcept;

    void UpdateOverlay(const MeshDrawInfo& info, const EditorViewportProjection& projection,
                       uint32 skipped) noexcept;
    void UpdateSocketNames(const EditorViewportProjection& projection) noexcept;
    // UV 상자의 변을 채널과 고른 변에 맞춘다. 너무 많아 그리지 않으면 거짓이다.
    bool UpdateUvEdges(const MeshDrawInfo& info) noexcept;
    // 펼친 채널이 라이트맵의 것이면 잘못된 texel을 찾아 상자에 칠한다. 아니면 칠을 감춘다. 찾은
    // 것은 그리는 메시나 해상도가 바뀔 때까지 쓴다.
    void UpdateUvMarks(const MeshDrawInfo& info) noexcept;
    Result<void> FindUvMarks(const MeshDrawLightmap& lightmap) noexcept;
    void ClearUvMarks() noexcept;

    void OnPick(const EditorPreviewPick& pick) noexcept;
    void PickElement(uint32 element, bool toggle) noexcept;
    // 고른 소켓을 모두 정점 vertex로 옮긴다.
    void SnapSockets(uint32 vertex) noexcept;
    void PickEdges(const PendingClick& click, const EditorViewportModifiers& modifiers) noexcept;
    bool Focus() noexcept;
    void WarnPick(ErrorCode error) const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // args_의 소켓과 충돌이 고른 것이다.
    SocketViewState* sockets_ = nullptr;
    CollisionViewState* collision_ = nullptr;
    bool started_ = false;
    DelegateHandle socketsChanged_{};
    // 마지막으로 본 고른 소켓이다. 새로 골랐는지를 안다.
    Array<uint32> seenSockets_;
    StaticMeshViewState views_;
    StaticMeshShapes shapes_;
    StaticMeshGizmo gizmo_;
    SharedPtr<StaticMeshOverlay> overlay_;
    SharedPtr<EditorViewportGizmoGuideView> guide_;

    // 푼 사본이 어느 메시의 것인지다. 읽기는 메시마다 한 번만 한다.
    Optional<MeshDrawKey> drawn_{};
    MeshDrawGeometry geometry_;
    bool geometryRead_ = false;
    bool geometryReady_ = false;
    Array<MeshWireLine> complexLines_;
    bool complexRead_ = false;
    bool complexReady_ = false;
    // 상한을 넘는 삼각형 수라 변을 모으지 않았다.
    bool complexTooMany_ = false;

    MeshEdgeSelection edges_;
    Optional<PendingClick> click_{};

    // UV 상자가 지금 보이는 것이다. 메시나 채널이 달라지면 모두, 고른 변이 달라지면 그것만 다시
    // 만든다.
    Optional<uint32> uvChannel_{};
    bool uvDirty_ = false;
    bool uvSelectionDirty_ = false;
    bool uvTooMany_ = false;
    // 상자가 변을 보이고 있다.
    bool uvShown_ = false;
    // 잘못된 texel을 찾은 라이트맵과 그 수다. 그리는 메시가 바뀌면 버린다.
    Optional<MeshDrawLightmap> uvMarked_{};
    bool uvMarksShown_ = false;
    uint32 overlappingTexels_ = 0;
    uint32 crowdedTexels_ = 0;
    // 소켓 이름의 자리를 구할 때 쓰는 임시 배열이다.
    Array<ViewportNameLabel> labels_;
};

} // namespace rocks::editor
