#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ProceduralMesh/ProceduralCollisionConvex.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <ProceduralMesh/ProceduralMeshSection.generated.h>
#include <ProceduralMesh/ProceduralMeshTangent.generated.h>
#include <ProceduralMesh/ProceduralMeshVertex.generated.h>
#include <ProceduralMesh/RuntimeCollisionMeshComponent.generated.h>
#include <TestSupport/Test.h>

// 모듈 형식 등록 시험이다(Docs/Design/DynamicMesh 3.1절).
using namespace rocks;
namespace procedural_mesh_module_tests_file {

TEST(ProceduralMeshModule_RegistersItsTypes) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterProceduralMeshTypes(registration));
    CHECK(types.AcquireValueType(TypeIdOf<ProceduralMeshTangent>(), TypeKind::Struct));
    CHECK(types.AcquireValueType(TypeIdOf<ProceduralMeshVertex>(), TypeKind::Struct));
    CHECK(types.AcquireValueType(TypeIdOf<ProceduralMeshSection>(), TypeKind::Struct));
    CHECK(types.AcquireValueType(TypeIdOf<ProceduralCollisionConvex>(), TypeKind::Struct));
    CHECK(types.Acquire(ObjectTypeIdOf<RuntimeCollisionMeshComponent>()));
    CHECK(types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>()));
}

} // namespace procedural_mesh_module_tests_file
