#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class MeshSource;
class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class BindingManager;
class DockManager;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorAssetSession;
class EditorCommands;
class EditorPreviewScene;
class EditorPreviewViewport;
class SkeletonModel;
class SkeletonSelection;

// 확장이 보는 스킨 메시 편집기 창이다(Docs/Design/MeshModeling 4.1절). 창의 안쪽 타입은 보이지
// 않는다. 창이 만들어 MeshEditorExtensionDesc::make에 준다. 확장이 부서질 때까지 산다. 여기서 받은
// 것도 그때까지만 쓴다. 셸 UI 스레드 전용이다.
//
// 사용 예:
//   const uint32 lod = host.Lod();
//   host.VisitMesh(MeshEditorHost::MeshVisit::CreateLambda(
//       [&](const SkeletalMeshComponent& component) noexcept { return ReadPose(component, lod);
//       }));
class MeshEditorHost {
public:
    virtual ~MeshEditorHost() = default;

    // --- 문서 ---

    virtual EditDocument& Document() const noexcept = 0;
    virtual EditCommands& Commands() const noexcept = 0;
    // 편집 중인 SkeletalMesh다.
    virtual ObjectHandle Mesh() const noexcept = 0;
    // 에셋을 저장하는 창이 아니면 null이다(시험).
    virtual EditorAssetSession* Assets() const noexcept = 0;

    // 메시의 LOD 수다(줄여서 만든 LOD도 센다). 메시를 읽지 못하면 0이다.
    virtual uint32 LodCount() const noexcept = 0;
    // LOD lod의 원본을 고칠 수 있는가다. 읽기 전용이거나 줄여서 만든 LOD(원본
    // 없음)이거나 Assets가 null이면 거짓이다.
    virtual bool CanEditLod(uint32 lod) const noexcept = 0;
    // LOD lod의 원본을 읽는다. 오류: 없는 LOD이거나 원본이 없음 NotFound, 패키지 읽기의 오류.
    virtual Result<void> ReadLodSource(uint32 lod, MeshSource& source) const noexcept = 0;
    // LOD lod의 원본을 source로 바꾼다. 열린 Transaction 안에서 부르고, 실행 취소는 그것에 함께
    // 든다. 섹션 정보와 머티리얼, 천은 묶음 이름으로 따라가고, 떨어진 천은 Warning으로 남긴다.
    // 실패하면 에셋은 그대로이고 Transaction은 열린 채다. 까닭은 Error로 남긴다. 오류: 읽기 전용
    // PermissionDenied, Assets가 null NotReady, 열린 Transaction이 없음 NotFound, 그 밖은
    // EditSkeletalMeshLodSource의 오류.
    virtual Result<void> WriteLodSource(uint32 lod, const MeshSource& source) noexcept = 0;

    // --- 화면 ---

    virtual ui::DockManager& Docks() const noexcept = 0;
    virtual const SharedPtr<ui::TextShaper>& Shaper() const noexcept = 0;
    // 알림과 대화상자를 띄우는 창 서비스다(시험에서는 null일 수 있다).
    virtual AssetEditorWindow* Window() const noexcept = 0;
    // 사용자 설정, 단축키, 셸 명령이다(시험에서는 null일 수 있다).
    virtual config::ConfigContext* Settings() const noexcept = 0;
    virtual const ui::BindingManager* Bindings() const noexcept = 0;
    virtual EditorCommands* ShellCommands() const noexcept = 0;
    // 이 확장의 코드 lease다. 확장보다 오래 살 수 있는 요소와 탭 생성기에 준다.
    virtual ModuleLease Lease() const noexcept = 0;

    // --- 미리보기 ---

    virtual EditorPreviewViewport& Viewport() const noexcept = 0;
    // 미리보기 장면이다. 만들지 못했으면 null이다.
    virtual EditorPreviewScene* Scene() const noexcept = 0;

    using MeshVisit = Delegate<Result<void>(const SkeletalMeshComponent&)>;
    // 로드된 미리보기 메시를 잠깐 읽는다. 컴포넌트는 원점에 배율 없이 있다. visit 안에서 World와
    // 에셋을 바꾸지 않는다. 오류: 장면이 없거나 로드 전 NotReady, visit의 오류.
    virtual Result<void> VisitMesh(const MeshVisit& visit) const noexcept = 0;
    // 미리보기의 메시를 보이거나 숨긴다. 확장이 자기 메시를 대신 그릴 때 쓴다. 확장이 부서지면 창이
    // 다시 보인다. 오류: 장면이 없음 NotReady.
    virtual Result<void> SetMeshShown(bool shown) noexcept = 0;

    // 고칠 LOD다. 사용자가 고른 LOD이고, 자동이면 그릴 수 있는 가장 낮은 번호다.
    virtual uint32 Lod() const noexcept = 0;
    // 미리보기 LOD를 고른다. 도구가 켜져 있으면 바뀌지 않는다.
    virtual void SetLod(uint32 lod) noexcept = 0;
    // 미리보기 값(고른 LOD, 강조한 섹션 등)이 바뀔 때마다 부른다. LOD가 정말 바뀌었는지는 듣는 쪽이
    // 견준다.
    virtual MulticastDelegate<void()>& OnPreviewChanged() noexcept = 0;

    // viewport 위에 놓을 화면이다(도구의 이름과 단추 등). 창마다 하나이고 앞의 것은 빠진다.
    // null이면 뺀다. 확장이 부서지면 창이 뺀다. 요소는 놓일 자리와 여백을 스스로 정하고, 빈 곳은
    // 입력을 받지 않아야 한다(Visibility::SelfHitTestInvisible). 오류: 할당 실패.
    virtual Result<void> SetViewportOverlay(const SharedPtr<ui::Element>& overlay) noexcept = 0;

    // --- 본 ---

    // 본, 가상 본, 소켓이다.
    virtual const SkeletonModel& Skeleton() const noexcept = 0;
    // 고른 본이다. Skeleton Tree와 viewport가 같은 값을 본다.
    virtual SkeletonSelection& BoneSelection() noexcept = 0;
    // 본이나 소켓이 바뀔 때마다 부른다. 고른 것은 그 앞에 맞춰져 있다.
    virtual MulticastDelegate<void()>& OnSkeletonChanged() noexcept = 0;
};

} // namespace rocks::editor
