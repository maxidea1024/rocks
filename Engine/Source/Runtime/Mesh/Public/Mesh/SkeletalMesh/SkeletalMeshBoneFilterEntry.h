#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

// LOD 설정 에셋이 뺄 본을 정하는 방식이다(Docs/Design/MeshAnimationAssets 6.9.1절).
namespace rocks {

// 적은 본을 뺄지 남길지다(UE EBoneFilterActionOption — 값 순서가 같다).
ROCKS_ENUM()
enum class SkeletalMeshBoneFilter : uint8 {
    // 적은 본과 그 자손을 뺀다.
    Remove ROCKS_ENUMERATOR(DisplayName = "Remove the specified joints and children"),
    // 적은 본과 그 조상만 남긴다.
    Keep ROCKS_ENUMERATOR(DisplayName = "Only keep the joints specified and parents")
};

// 본 하나다(UE FBoneFilter). 메시에 없는 본은 건너뛴다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshBoneFilterEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Bone Filter", DisplayName = "Bone Name") Name bone;
    // 이 본은 셈에서 뺀다. Remove면 바로 아래 자식부터 빼고, Keep이면 부모부터 남긴다.
    ROCKS_PROPERTY(Edit, Category = "Bone Filter",
                   Help = "Leave this bone out of the filter. Remove starts at its children, and "
                          "Keep starts at its parent.")
    bool excludeSelf = false;
};

} // namespace rocks
