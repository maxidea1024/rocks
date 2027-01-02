#pragma once

#include "../MeshEditorWindow.h"
#include "MeshPreviewState.h"

#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorViewport/EditorPreviewMesh.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/Object.h>

namespace rocks {
class ObjectRegistry;
class Package;
class SkeletalMeshComponent;
class StaticMesh;
class World;
struct EditorSectionView;
struct SkinnedMeshShared;
} // namespace rocks

namespace rocks::editor {

class EditorPreviewScene;
class EditorPreviewViewport;
class EditorViewportModuleApi;
class ShellSceneRendering;
struct AssetEditorArgs;
struct EditorPreviewPick;
struct EditorViewportClick;
struct PanelSelfCheckContext;

// 미리보기가 그리는 정적 메시다(MeshPreview::VisitStaticMesh). 부름이 끝나면 쓸 수 없다.
struct PreviewStaticMesh {
    ObjectHandle handle{};
    const StaticMesh& value;
    // 메시의 bulk를 담은 패키지다.
    const Package& package;
    ObjectRegistry& registry;
};

// 메시 편집기의 미리보기다(Docs/Design/MeshEditor 13.4절, RocksStrata 48.8절 AP4 — UE
// SStaticMeshEditorViewport·SAnimationEditorViewport + FAdvancedPreviewScene). 미리보기 장면에 메시
// 컴포넌트 하나를 놓고, 메시가 로드되면 바닥과 카메라를 맞춘다. 스킨 메시는 기준 자세이고,
// viewport가 보이고 Realtime인 동안 천이 움직인다(15.5절). 메시를 보일 수 없으면 까닭을 글로
// 보인다. 창 상태(MeshPreviewState)의 LOD로 그리고, 그 강조·격리를 보인다. 스킨 메시는 섹션을
// 클릭으로 강조하고, F가 강조한 섹션을 맞추고(13.5절), 오른쪽 클릭이 섹션 메뉴를 연다(13.6절).
//
// 사용 예(창 내용 짓기):
//   auto preview = UniquePtr<MeshPreview>::TryMake(allocator, allocator);
//   if (auto built = preview.Value()->Build(*args.editor, kind, state); !built) { return built; }
//   ...preview.Value()->Viewport()를 Viewport 탭 내용으로...
//   preview.Value()->Release();   // 문서를 닫기 전, 창보다 먼저
//
// 수명: state와 셸 서비스는 Release까지 산다. viewport 요소는 창이 더 쥘 수 있다(Release 뒤 안내
// 글만 보인다). 스레드: UI 스레드 전용이다.
class MeshPreview final : private PreviewWorldFrameClient {
public:
    explicit MeshPreview(Allocator& allocator) noexcept;
    ~MeshPreview() noexcept;

    MeshPreview(const MeshPreview&) = delete;
    MeshPreview& operator=(const MeshPreview&) = delete;

    // viewport와 장면을 짓는다. 장면을 만들 수 없으면(셸 렌더 없음·만들기 실패) viewport만 두고
    // 성공이다 — 까닭은 로그와 안내 글이다(메시 세부는 그대로 편집할 수 있다). 오류: 문서가 에셋
    // 문서가 아님 InvalidArgument, viewport 만들기의 오류, state 듣기의 오류.
    // viewports는 viewport에서 바꾼 조명을 저장할 모듈이다(없으면 이 창에만 남는다).
    Result<void> Build(const AssetEditorArgs& editor, MeshEditorKind kind, MeshPreviewState& state,
                       EditorViewportModuleApi* viewports = nullptr) noexcept;

    // 장면을 부순다(여러 번 불러도 된다).
    void Release() noexcept;

    const SharedPtr<EditorPreviewViewport>& Viewport() const noexcept {
        return viewport_;
    }

    // 프레임마다 숨길 섹션을 묻는 함수다: 그리는 메시 LOD를 받아 섹션 번호를 더한다. 비우면 모두
    // 보인다. 스킨 메시만 쓴다(칠하는 천에 묶인 섹션 — 14.7절 7). 묻는 대상이 부서지기 전에 비운다.
    using HiddenSections = Delegate<Result<void>(uint32 meshLod, Array<uint32>& out)>;
    void SetHiddenSections(HiddenSections&& hidden) noexcept;

    // 프레임마다 천을 멈출지 묻는 함수다. 참이면 천을 스킨 자세로 그린다. 참이던 답이 거짓이 되면
    // 기준 자세에서 다시 움직인다(15.5절 3). 비우면 멈추지 않는다. 스킨 메시만 쓴다. 묻는 대상이
    // 부서지기 전에 비운다.
    using ClothStopped = Delegate<bool()>;
    void SetClothStopped(ClothStopped&& stopped) noexcept;

    // F가 강조한 섹션을 맞출 때 그 경계(메시 공간 cm)를 묻는 함수다. 빈 값이면 카메라를 그대로
    // 둔다. 묻는 대상이 부서지기 전에 비운다.
    using SectionBounds = Delegate<Optional<Box<double>>(MeshSectionRef)>;
    void SetSectionBounds(SectionBounds&& bounds) noexcept;

    // 섹션을 오른쪽 클릭했을 때 부르는 함수다. 그 섹션은 이미 강조했다. 스킨 메시만 부른다. 부르는
    // 대상이 부서지기 전에 비운다.
    using SectionMenu = Delegate<void(MeshSectionRef, const EditorViewportClick&)>;
    void SetSectionMenu(SectionMenu&& menu) noexcept;

    // 그리는 메시나 그 LOD가 바뀔 때마다 부르는 함수다(걸고 난 첫 프레임에도 부른다). 스킨 메시만
    // 부른다. 부르는 동안만 mesh를 읽고, World를 바꾸지 않는다. 부르는 대상이 부서지기 전에 비운다.
    using SkinnedLodShown = Delegate<void(const SkinnedMeshShared& mesh, uint32 lod)>;
    void SetSkinnedLodShown(SkinnedLodShown&& shown) noexcept;
    // 지금 그리는 메시와 LOD를 다음 프레임에 다시 알린다. 알림을 받지 않고 지낸 뒤에 부른다.
    void RepeatSkinnedLod() noexcept;

    // 그리는 정적 메시가 바뀔 때마다 부르는 함수다(걸고 난 첫 프레임에도, 쿠킹이 끝나 새 결과를
    // 그릴 때도 부른다). 정적 메시만 부른다. 부르는 동안만 mesh를 읽고, World를 바꾸지 않는다.
    // 부르는 대상이 부서지기 전에 비운다.
    using StaticMeshShown = Delegate<void(const PreviewStaticMesh& mesh)>;
    void SetStaticMeshShown(StaticMeshShown&& shown) noexcept;

    // 프레임마다 메시 알림 뒤에 부르는 함수다. StaticMeshShown과 달리 World를 바꿔도 되고
    // VisitStaticMesh로 읽어도 된다. 정적 메시만 부르고, 로드 전에도 부른다. 부르는 대상이
    // 부서지기 전에 비운다.
    using StaticMeshFrame = Delegate<void()>;
    void SetStaticMeshFrame(StaticMeshFrame&& frame) noexcept;

    // 프레임마다 미리보기 컴포넌트의 morph 가중치를 맞추는 함수다. 바뀐 가중치는 World가 멈춰
    // 있어도 그려진다. 비우면 마지막 값이 남는다. 스킨 메시만 부르고, 메시가 로드된 뒤에만 부른다.
    // 부르는 대상이 부서지기 전에 비운다.
    using MorphWeights = Delegate<Result<void>(SkeletalMeshComponent&)>;
    void SetMorphWeights(MorphWeights&& weights) noexcept;

    // 프레임마다 미리보기 컴포넌트에 본 자세를 넣는 함수다(17.13절 2). 넣은 것이 바뀌었으면 참을
    // 돌려준다. 그러면 World가 멈춰 있어도 새 자세를 그린다. 비우면 마지막 값이 남는다. 스킨 메시만
    // 부르고, 메시가 로드된 뒤에만 부른다. 부르는 대상이 부서지기 전에 비운다.
    using BonePose = Delegate<Result<bool>(SkeletalMeshComponent&)>;
    void SetBonePose(BonePose&& pose) noexcept;

    // 그리는 자세가 바뀔 때마다 부르는 함수다: 메시, LOD, BonePose가 넣은 자세. 부르는 동안
    // VisitSkeletalMesh로 읽어도 된다. 스킨 메시만 부른다. 부르는 대상이 부서지기 전에 비운다.
    using SkeletalPoseShown = Delegate<void()>;
    void SetSkeletalPoseShown(SkeletalPoseShown&& shown) noexcept;

    // 클릭의 답을 섹션보다 먼저 받는 함수다. 참이면 섹션을 고르지 않고 섹션 메뉴도 열지 않는다.
    // 스킨 메시만 부른다(본과 소켓 — 17.5절 7). 부르는 대상이 부서지기 전에 비운다.
    using ElementPick = Delegate<bool(const EditorPreviewPick&)>;
    void SetElementPick(ElementPick&& pick) noexcept;

    // 강조한 섹션이 없을 때 F를 받는 함수다. 카메라를 맞췄으면 참이고, 거짓이면 메시 전체를
    // 맞춘다. 스킨 메시만 부른다. 부르는 대상이 부서지기 전에 비운다.
    using ElementFocus = Delegate<bool()>;
    void SetElementFocus(ElementFocus&& focus) noexcept;

    // 프레임마다 메시의 LOD와 자세를 맞춘 뒤에 부르는 함수다. World를 바꿔도 된다. 스킨 메시만
    // 부르고, 로드 전에도 부른다. 부르는 대상이 부서지기 전에 비운다.
    using SkeletalFrame = Delegate<void(double seconds)>;
    void SetSkeletalFrame(SkeletalFrame&& frame) noexcept;

    // 메시 컴포넌트를 보이거나 숨긴다(처음은 보임). 숨겨도 자세와 LOD는 계속 맞춘다. 오류: 장면이
    // 없음 NotReady.
    Result<void> SetMeshShown(bool shown) noexcept;

    // 미리보기 장면이 있는가다(시험).
    bool HasScene() const noexcept {
        return static_cast<bool>(scene_);
    }

    // 미리보기 장면이다(없으면 null).
    EditorPreviewScene* Scene() const noexcept {
        return scene_.Get();
    }

    // 미리보기 World의 메시 컴포넌트다(장면이 없으면 빈 handle — self-test).
    ObjectHandle Component() const noexcept {
        return mesh_.Component();
    }

    // 메시 컴포넌트가 지금 그리는 LOD다(장면이 없으면 빈 값 — 시험·self-test).
    Optional<int32> ShownLod() const noexcept;

    // 로드된 정적 메시를 잠깐 읽는다(16.6절 2). visit 안에서 World와 에셋 상태를 바꾸지 않는다.
    // 오류: 장면이 없거나 로드 전이거나 스킨 메시면 NotReady, visit의 오류.
    //
    // 사용 예:
    //   auto read = preview.VisitStaticMesh(MeshPreview::StaticMeshVisitor::CreateLambda(
    //       [&count](const PreviewStaticMesh& mesh) noexcept {
    //           count = mesh.value.materialSlots.Size();
    //           return Result<void>::Success();
    //       }));
    using StaticMeshVisitor = Delegate<Result<void>(const PreviewStaticMesh&)>;
    Result<void> VisitStaticMesh(const StaticMeshVisitor& visit) const noexcept;

    // 로드된 스킨 메시의 컴포넌트를 잠깐 읽는다(17.5절 2). visit 안에서 World와 에셋 상태를 바꾸지
    // 않는다. 컴포넌트는 원점에 배율 없이 있으므로 component 공간이 곧 메시 공간이다. 오류: 장면이
    // 없거나 로드 전이거나 정적 메시면 NotReady, visit의 오류.
    using SkeletalMeshVisitor = Delegate<Result<void>(const SkeletalMeshComponent&)>;
    Result<void> VisitSkeletalMesh(const SkeletalMeshVisitor& visit) const noexcept;

    // 메시가 화면에 보이고 장면에 기다리는 자원이 없는가다(self-test). 장면이 없으면 거짓이다.
    bool IsSettled() const noexcept;

    // self-test 검사다: 메시가 로드돼 장면이 다 그려질 때까지 프레임을 돌리고 창을 캡처한다
    // (StaticMeshPreview.ppm·SkeletalMeshPreview.ppm). context.waitsOnly면 기다리기만 하고, 장면이
    // 없으면 거짓이다. 그 밖에 context에 프레임·캡처 함수가 없으면 아무것도
    // 보지 않고 참이다.
    bool SelfCheck(const PanelSelfCheckContext& context) const noexcept;

private:
    // --- PreviewWorldFrameClient --- (창 상태의 LOD를 컴포넌트에 주고 스킨 자세와 천을 맞춘다)
    void UpdateFrame(double seconds) noexcept override;

    Result<void> BuildScene(const AssetEditorArgs& editor, AssetId mesh) noexcept;
    Result<void> UpdateSkeletal(World& world, int32 forcedLodModel) noexcept;
    // component가 그리는 메시와 LOD가 앞에 알린 것과 다르면 알린다.
    void NotifySkinnedLod(const SkeletalMeshComponent& component) noexcept;
    // 본 자세를 넣는다. 자세가 바뀌었으면 참이다. 실패는 한 번 로그로 남긴다.
    bool WriteBonePose(SkeletalMeshComponent& component) noexcept;
    // component가 그리는 메시와 LOD가 앞에 본 것과 다르면 참이다.
    bool TakePoseMesh(const SkeletalMeshComponent& component) noexcept;
    // 그리는 정적 메시가 앞에 알린 것과 다르면 알린다.
    void NotifyStaticMesh() noexcept;
    // World를 돌릴지와 천을 멈출지를 지금 viewport와 칠하기에 맞춘다(스킨 메시).
    Result<void> UpdateCloth(World& world) noexcept;
    // 창 상태의 강조·격리와 숨길 섹션을 모아, 바뀌었으면 렌더 장면에 준다.
    Result<void> UpdateSections(World& world) noexcept;
    // view에 창 상태의 강조·격리를 넣는다(섹션 값은 lod의 것만).
    void FillMarks(uint32 lod, EditorSectionView& view) const noexcept;
    // 클릭한 자리의 섹션을 강조한다. 메시가 없는 자리면 강조를 지운다. 오른쪽 클릭이면 섹션 메뉴도
    // 부른다.
    void OnPick(const EditorPreviewPick& pick) noexcept;
    // F다: 강조한 섹션, elementFocus_ 차례로 맞춘다. 맞춘 것이 없으면 거짓이다.
    bool Focus() noexcept;
    // 강조한 섹션이 있으면 카메라를 맞추고 참이다.
    bool FocusSection() noexcept;
    // 로드된 메시의 경계다(기다리는 중이면 빈 값). 실패했으면 안내 글을 보인다.
    Optional<Box<double>> TargetBounds() noexcept;
    // 스킨 메시의 기준 자세 경계다(천을 뺀 값 — 바닥과 하늘을 맞춘다). 로드 전이면 빈 값이다.
    Optional<Box<double>> RestBounds() const noexcept;
    void OnStateChanged() noexcept;
    void ReleaseScene() noexcept;

    Allocator& allocator_;
    MeshEditorKind kind_ = MeshEditorKind::Static;
    MeshPreviewState* state_ = nullptr;
    DelegateHandle stateChanged_{};
    PreviewWorldHost* worlds_ = nullptr;
    SharedPtr<EditorPreviewViewport> viewport_{};
    UniquePtr<EditorPreviewScene> scene_;
    ShellSceneRendering* scenes_ = nullptr;
    EditorPreviewMesh mesh_;
    HiddenSections hidden_{};
    ClothStopped clothStopped_{};
    SectionBounds sectionBounds_{};
    SectionMenu sectionMenu_{};
    SkinnedLodShown skinnedLodShown_{};
    StaticMeshShown staticMeshShown_{};
    StaticMeshFrame staticMeshFrame_{};
    SkeletalFrame skeletalFrame_{};
    MorphWeights morphWeights_{};
    bool morphFailureReported_ = false;
    BonePose bonePose_{};
    bool poseFailureReported_ = false;
    // 바뀐 자세를 아직 정점에 반영하지 못했다. 실패하면 다음 프레임에 다시 한다.
    bool poseNotSkinned_ = false;
    SkeletalPoseShown skeletalPoseShown_{};
    // skeletalPoseShown_에 마지막으로 알린 메시와 LOD다.
    uint64 poseGeneration_ = 0;
    int32 poseLod_ = -1;
    ElementPick elementPick_{};
    ElementFocus elementFocus_{};
    // skinnedLodShown_에 마지막으로 알린 메시(SkinnedMeshShared::generation)와 LOD다.
    uint64 shownGeneration_ = 0;
    int32 shownLod_ = -1;
    // staticMeshShown_에 마지막으로 알린 메시다.
    ObjectHandle shownStaticMesh_{};
    // 숨길 섹션을 물을 때 쓰는 임시 배열이다.
    Array<uint32> nextHidden_;
    bool failureShown_ = false;
    // 크기 없는 메시(LOD가 없는 빈 메시)에 화면을 맞췄는가다. 크기가 생기면 다시 맞춘다.
    bool framedEmpty_ = false;
    bool updateFailureReported_ = false;
    bool clothFailureReported_ = false;
};

} // namespace rocks::editor
