#pragma once

#include <Core/Memory/Allocator.h>
#include <Foliage/FoliageType.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 정적 메시를 놓는 식생이다(Docs/Design/Foliage 8.3절 — UE UFoliageType_InstancedStaticMesh).
//
// 메시와 머티리얼은 hard 참조다. 레벨이 이 에셋을 쓰면 메시까지 함께 쿠킹되고, 머티리얼은 인스턴스
// 메시에 쓰인다는 것을 이 참조로 안다.
//
// 사용 예(에셋을 만드는 도구):
//   registry.SetReference(access, type, pointer->mesh, meshHandle);
//   registry.InsertReferenceAt(access, type, pointer->overrideMaterials, 0, {});   // 메시의 것
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_FOLIAGE_API FoliageTypeStaticMesh final : public FoliageType {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliageTypeStaticMesh(Allocator& allocator) noexcept
        : FoliageType(allocator), overrideMaterials(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Mesh", Help = "Mesh placed by this foliage.")
    ObjectRef<StaticMesh> mesh;

    // 메시의 재질 칸을 바꾼다(빈 칸은 메시의 것이다).
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help =
                       "Material overrides of the mesh. An empty entry keeps the material of the "
                       "mesh.")
    ObjectRefArray<MaterialBase> overrideMaterials;
};

} // namespace rocks
