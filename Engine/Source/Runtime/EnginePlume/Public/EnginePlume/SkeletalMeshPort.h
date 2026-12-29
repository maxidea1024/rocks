#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeUserParameterBinding.h>
#include <World/SoftEntityId.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

namespace rocks {

// 스킨 메시의 뼈·소켓·삼각형·정점을 읽고 표본을 뽑는 포트다(UE UNiagaraDataInterfaceSkeletalMesh
// "Skeletal Mesh Reader" — Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md). 멤버
// 핀은 "SkeletalMesh"이고 함수는 판 11이다(CPU). 컴포넌트는 meshUserParameter가 묶였으면 그 값에서,
// 아니면 sourceMode 차례로 찾는다(9.21.4절): 원천 컴포넌트·원천 Actor, 효과가 붙은 부모, 효과
// 컴포넌트의 직접 자식, 기본 메시, 편집 World의 미리보기 메시. 컴포넌트가 있으면 그 pose를 World
// 공유 skinning 데이터로 읽는다(9.21.5절).
//
// 사용 예(입자를 캐릭터 뼈 위치에 둔다):
//   port.sourceMode = PlumeSkeletalMeshSourceMode::AttachParent;
//   // 그래프: RandomFilteredBone(SkeletalMesh = port) → GetSkinnedBoneDataWS → Particles.Position
//
// 효과 컴포넌트 User 포트로 쓰면 EffectComponent::SetSkeletalMeshPortComponent·
// SetSkeletalMeshPortSamplingRegions·SetSkeletalMeshPortFilteredBones·
// SetSkeletalMeshPortFilteredSockets가 실행 중 원천과 목록을 바꾼다(9.21.10절).
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS(DisplayName = "Skeletal Mesh Reader")
class ROCKS_ENGINEPLUME_API SkeletalMeshPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit SkeletalMeshPort(Allocator& allocator) noexcept;

    // 저장 칸 모두와 원천 컴포넌트가 같은가(UE Equals 2690).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 저장 칸 모두와 원천 컴포넌트를 복사한다(UE CopyToInternal 2722). 메시 참조는 soft 참조라 다른
    // Registry로도 복사된다. 오류: 할당 실패.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 칸 사본을 가진 실행 객체다. 오류: 이름 칸을 읽을 Registry가 없으면 InvalidArgument, 할당
    // 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
    // sourceMode가 Default·DefaultMeshOnly이고 defaultMesh가 비지 않았으면 그것을 낸다(9.21.4절 —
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
                   Help = "Controls how to retrieve the Skeletal Mesh Component to attach to.")
    PlumeSkeletalMeshSourceMode sourceMode = PlumeSkeletalMeshSourceMode::Default;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Mesh",
                   Help = "Mesh used to sample from when not overridden by a source actor from the "
                          "scene. Only available in editor for previewing. This is removed in "
                          "cooked builds.")
    SoftObjectRef<SkeletalMesh> previewMesh;
#endif
    // 모드가 쓰지 않는 칸은 편집만 막고 값은 지우지 않는다(9.21.9절 — UE CanEditChange 2590–2606,
    // PUD347과 같다).
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   EnableIf = "sourceMode == PlumeSkeletalMeshSourceMode::Default || "
                              "sourceMode == PlumeSkeletalMeshSourceMode::DefaultMeshOnly",
                   Help = "Mesh used to sample from when not overridden by a source actor from the "
                          "scene. This mesh is NOT removed from cooked builds.")
    SoftObjectRef<SkeletalMesh> defaultMesh;
    ROCKS_PROPERTY(Edit, Category = "Mesh", DisplayName = "Source Actor",
                   EnableIf = "sourceMode == PlumeSkeletalMeshSourceMode::Default || "
                              "sourceMode == PlumeSkeletalMeshSourceMode::Source",
                   Help = "The source actor from which to sample. Takes precedence over the direct "
                          "mesh. Note that this can only be set when used as a user variable on a "
                          "component in the world.")
    SoftEntityId sourceActor;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "If defined, the supplied tags will be used to identify a valid "
                          "component.")
    Array<Name> componentTags;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "Class type we should look for when attaching defaults to Skeletal Mesh "
                          "Component if unset.")
    ClassRef<SkinnedMeshComponent> optionalComponentClass;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "Reference to a user parameter if we're reading one.")
    PlumeUserParameterBinding meshUserParameter;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "Selects which skinning mode to use, for most cases Skin On The Fly will "
                          "cover your requirements, see individual tooltips for more information.")
    PlumeSkeletalMeshSkinningMode skinningMode = PlumeSkeletalMeshSkinningMode::SkinOnTheFly;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "Sampling regions on the mesh from which to sample. Leave this empty to "
                          "sample from the whole mesh.")
    Array<Name> samplingRegions;
    ROCKS_PROPERTY(Edit, Category = "Mesh", DisplayName = "Whole Mesh LOD",
                   Help = "If no regions are specified, we'll sample the whole mesh at this LOD "
                          "index. -1 will use the lowest quality LOD available, i.e. Number of "
                          "LODs - 1.")
    int32 wholeMeshLod = -1;
    ROCKS_PROPERTY(Edit, Category = "Skeleton",
                   Help = "Set of filtered bones that can be used for sampling. Select from these "
                          "with GetFilteredBone and RandomFilteredBone.")
    Array<Name> filteredBones;
    ROCKS_PROPERTY(Edit, Category = "Skeleton",
                   Help =
                       "Set of filtered sockets that can be used for sampling. Select from these "
                       "with GetFilteredSocket and RandomFilteredSocket.")
    Array<Name> filteredSockets;
    // excludeBone(인라인 토글)이 참일 때만 편집한다(UE EditCondition·InlineEditConditionToggle).
    // 기본값은 None이다: UE 기본 "root"는 엔진 이름 pool 밖이라 칸 기본값이 될 수 없다(PUD381 —
    // excludeBone이 거짓이라 기본 객체의 동작은 같다).
    ROCKS_PROPERTY(Edit, Category = "Skeleton", EnableIf = "excludeBone",
                   Help = "Optionally remove a single bone from Random / Random Unfiltered access. "
                          "You can still include this bone in filtered list and access using the "
                          "direct index functionality.")
    Name excludeBoneName;
    ROCKS_PROPERTY(Edit, Category = "Skeleton", InlineToggle) bool excludeBone = false;
    ROCKS_PROPERTY(Edit, Category = "Experimental - UV Mapping",
                   Help = "UV set the UV lookup functions read.")
    int32 uvSetIndex = 0;
    ROCKS_PROPERTY(Edit, Category = "Performance",
                   Help = "When this option is disabled, we use the previous frame's data for the "
                          "skeletal mesh and can often issue the simulation early. This greatly "
                          "reduces overhead and allows the game thread to run faster, but comes at "
                          "a tradeoff if the dependencies might leave gaps or other visual "
                          "artifacts.")
    bool requireCurrentFrameData = true;
    ROCKS_PROPERTY(Edit, Category = "Performance",
                   Help = "Overrides the project setting and allows you to opt out of reading from "
                          "deformed geometry. There is no performance gain from doing this, the "
                          "branches will still exist in the generated code.")
    bool readDeformedGeometry = true;

private:
    // 실행 중 원천 컴포넌트(저장하지 않는다 — SourceComponent 주석).
    ROCKS_NATIVE() ObjectHandle sourceComponent_;
};

} // namespace rocks
