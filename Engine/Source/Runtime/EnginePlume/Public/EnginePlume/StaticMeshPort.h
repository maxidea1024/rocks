#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EnginePlume/PlumeStaticMeshSectionFilter.h>
#include <EnginePlume/PlumeStaticMeshSourceMode.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeUserParameterBinding.h>
#include <World/SoftEntityId.h>

namespace rocks {

// 정적 메시의 정점·삼각형·소켓·섹션을 읽고 표본을 뽑는 포트다(UE UNiagaraDataInterfaceStaticMesh
// "Static Mesh Reader" — Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md). 멤버 핀은
// "StaticMesh"이고 함수는 판 4다(CPU). 메시는 sourceMode 차례로 찾는다(9.20.4절): 원천 컴포넌트·
// 원천 Actor, User 매개변수(Actor·정적 메시 컴포넌트·정적 메시), 효과가 붙은 부모, 기본 메시, 편집
// World의 미리보기 메시. 찾은 메시 에셋은 인스턴스가 lease로 붙잡고 고른 LOD의 정점 창을 연다.
//
// 사용 예(입자를 메시 표면에 뿌린다):
//   port.sourceMode = PlumeStaticMeshSourceMode::DefaultMeshOnly;
//   (void)port.defaultMesh.TryAssign(rockAsset, StringView());
//   // 그래프: RandomTriangle(StaticMesh = port) → GetTriangleWS → Particles.Position
//
// 효과 컴포넌트 User 포트로 쓰면 EffectComponent::SetStaticMeshPortComponent·SetStaticMeshPortMesh·
// SetStaticMeshPortInstanceIndex가 실행 중 원천을 바꾼다(9.20.11절).
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS(DisplayName = "Static Mesh Reader")
class ROCKS_ENGINEPLUME_API StaticMeshPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit StaticMeshPort(Allocator& allocator) noexcept;

    // 저장 칸 모두와 원천 컴포넌트가 같은가(UE Equals).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 저장 칸 모두와 원천 컴포넌트를 복사한다(UE CopyToInternal). 메시 참조는 soft 참조라 다른
    // Registry로도 복사된다. 오류: 할당 실패.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 칸 사본을 가진 실행 객체다. 오류: 이름 칸을 읽을 Registry가 없으면 InvalidArgument, 할당
    // 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
    // sourceMode가 Default·DefaultMeshOnly이고 defaultMesh가 비지 않았으면 그것을 낸다(9.20.4절 —
    // 시스템 쿠킹이 Hard 의존으로 적는다). previewMesh는 편집 전용이라 내지 않는다.
    Result<void> CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept override;

    // 실행 중 원천 컴포넌트다(저장하지 않는다 — UE SourceComponent). World 객체 handle이다.
    ObjectHandle SourceComponent() const noexcept {
        return sourceComponent_;
    }

    void SetSourceComponent(ObjectHandle component) noexcept {
        sourceComponent_ = component;
    }

    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "Controls how to retrieve the Static Mesh Component to attach to.")
    PlumeStaticMeshSourceMode sourceMode = PlumeStaticMeshSourceMode::Default;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Mesh",
                   Help = "Mesh used to sample from when not overridden by a source actor from the "
                          "scene. Only available in editor for previewing. This is removed in "
                          "cooked builds.")
    SoftObjectRef<StaticMesh> previewMesh;
#endif
    // 모드가 쓰지 않는 칸은 편집만 막고 값은 지우지 않는다(9.20.10절 — UE CanEditChange, PUD347).
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   EnableIf = "sourceMode == PlumeStaticMeshSourceMode::Default || "
                              "sourceMode == PlumeStaticMeshSourceMode::DefaultMeshOnly",
                   Help = "Mesh used to sample from when not overridden by a source actor from the "
                          "scene. This mesh is NOT removed from cooked builds.")
    SoftObjectRef<StaticMesh> defaultMesh;
    ROCKS_PROPERTY(Edit, Category = "Mesh", DisplayName = "Source Actor",
                   EnableIf = "sourceMode == PlumeStaticMeshSourceMode::Default || "
                              "sourceMode == PlumeStaticMeshSourceMode::Source",
                   Help = "The source actor from which to sample. Takes precedence over the direct "
                          "mesh. Note that this can only be set when used as a user variable on a "
                          "component in the world.")
    SoftEntityId sourceActor;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "Array of filters the can be used to limit sampling to certain sections "
                          "of the mesh.")
    PlumeStaticMeshSectionFilter sectionFilter;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Mesh",
                   Help = "If true we capture the transforms from the mesh component each frame.")
    bool captureTransformsPerFrame = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Mesh",
                   Help =
                       "If true then the mesh velocity is taken from the mesh component's physics "
                       "data. Otherwise it will be calculated by diffing the component transforms "
                       "between ticks, which is more reliable but won't work on the first frame.")
    bool usePhysicsBodyVelocity = false;
    ROCKS_PROPERTY(Edit, Category = "LOD", DisplayName = "Allow Sampling From Streaming LODs",
                   Help =
                       "When true, we allow this port to sample from streaming LODs. Selectively "
                       "overriding the CVar plume.static_mesh.use_inline_lods_only.")
    bool allowSamplingFromStreamingLods = false;
    ROCKS_PROPERTY(Edit, Category = "LOD", DisplayName = "LOD Index",
                   Help = "Static Mesh LOD to sample. When the desired LOD is not available, the "
                          "next available LOD is used. When LOD Index is negative, Desired LOD = "
                          "Num LODs - LOD Index.")
    int32 lodIndex = 0;
    ROCKS_PROPERTY(Edit, Category = "LOD", DisplayName = "LOD Index User Parameter",
                   Help = "Reference to a user parameter if we're reading one.")
    PlumeUserParameterBinding lodIndexUserParameter;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help =
                       "Mesh parameter binding can be either an Actor (in which case we find the "
                       "component), static mesh component or a static mesh.")
    PlumeUserParameterBinding meshParameterBinding;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "When attached to an Instanced Static Mesh, which instance should be "
                          "read from.")
    int32 instanceIndex = -1;
    ROCKS_PROPERTY(Edit, Category = "Mesh", Help = "List of filtered sockets to use.")
    Array<Name> filteredSockets;

private:
    // 실행 중 원천 컴포넌트(저장하지 않는다 — SourceComponent 주석).
    ROCKS_NATIVE() ObjectHandle sourceComponent_;
};

} // namespace rocks
