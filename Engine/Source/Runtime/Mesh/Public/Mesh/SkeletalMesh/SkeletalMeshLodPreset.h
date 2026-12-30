#pragma once

#include <Animation/AnimationClip.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/SkeletalMeshBoneFilterEntry.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// LOD 설정 에셋(SkeletalMeshLodSettings)의 LOD 하나다(Docs/Design/MeshAnimationAssets 6.9.1절, UE
// FSkeletalMeshLODGroupSettings). 메시의 SkeletalMeshSourceLod에서 여러 메시가 함께 쓸 수 있는
// 값만 갖는다. 필드의 뜻은 그쪽과 같다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshLodPreset {
    ROCKS_GENERATED_BODY()

    // UE 생성자 기본값이다.
    static constexpr float DefaultScreenSize = 0.3f;
    static constexpr float DefaultWeightOfPrioritization = 1.0f;

    explicit SkeletalMeshLodPreset(Allocator& allocator) noexcept
        : screenSize(allocator), bones(allocator), bonesToPrioritize(allocator),
          sectionsToPrioritize(allocator), bakePose(allocator) {
        screenSize.defaultValue = DefaultScreenSize;
    }

    ROCKS_PROPERTY(Edit, Category = "LOD Info") PerPlatformFloat screenSize;
    ROCKS_PROPERTY(Edit, Category = "LOD Info", DisplayName = "LOD Hysteresis")
    float lodHysteresis = 0.0f;
    // 뺄 본이다. boneFilter가 bones를 빼는 목록으로 볼지 남기는 목록으로 볼지 정한다.
    ROCKS_PROPERTY(Edit, Category = "LOD Info", DisplayName = "Bone Filter Action")
    SkeletalMeshBoneFilter boneFilter = SkeletalMeshBoneFilter::Remove;
    ROCKS_PROPERTY(Edit, Category = "LOD Info", DisplayName = "Bone List", ElementTitle = "bone")
    Array<SkeletalMeshBoneFilterEntry> bones;
    ROCKS_PROPERTY(Edit, Category = "LOD Info") Array<Name> bonesToPrioritize;
    ROCKS_PROPERTY(Edit, Category = "LOD Info") Array<int32> sectionsToPrioritize;
    ROCKS_PROPERTY(Edit, Category = "LOD Info", Min = 0)
    float weightOfPrioritization = DefaultWeightOfPrioritization;
    ROCKS_PROPERTY(Edit, Category = "LOD Info") SoftObjectRef<AnimationClip> bakePose;
    // baseLod가 메시에서 쓸 수 없는 번호면 쓸 수 있는 가장 가까운 번호로 바꿔 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Reduction Settings") SkeletalMeshReductionSettings reduction;
};

} // namespace rocks
