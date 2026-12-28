#pragma once

#include <AssetRuntime/Package.h>
#include <AssetRuntime/PerPlatformInt32.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodPreset.h>
#include <Meta/Annotations.h>

namespace rocks {

// 여러 스킨 메시가 함께 쓰는 LOD 설정 에셋이다(Docs/Design/MeshAnimationAssets 6.9절, UE
// USkeletalMeshLODSettings). 메시가 lodSettings로 가리키면 이 에셋의 값이 메시의 LOD 값을 정한다.
// 값을 메시에 쓰는 함수는 MeshTools의 ApplySkeletalMeshLodPresets이고, 쿠킹도 그것을 쓴다. 메시의
// 참조가 EditorOnly라 쿠킹 결과에는 들어가지 않는다.
//
// 사용 예:
//   SkeletalMeshLodPreset preset(allocator);
//   preset.screenSize.defaultValue = 0.15f;
//   preset.reduction.percentTriangles = 0.125f;
//   (void)settings.lods.TryPushBack(Move(preset));   // 쓰기 Borrow 안에서
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_MESH_API SkeletalMeshLodSettings final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SkeletalMeshLodSettings(Allocator& allocator) noexcept
        : minLod(allocator), lods(allocator) {
    }

    // 메시의 최소 LOD다(SkeletalMesh::minLod).
    ROCKS_PROPERTY(Edit, Category = "LOD Settings", DisplayName = "Minimum LOD")
    PerPlatformInt32 minLod;
    // LOD 0부터의 값이다. 메시의 LOD가 더 많으면 나머지 LOD는 메시의 값을 쓰고, 더 적으면 남는
    // 원소는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "LOD Settings", DisplayName = "LODs")
    Array<SkeletalMeshLodPreset> lods;
};

} // namespace rocks
