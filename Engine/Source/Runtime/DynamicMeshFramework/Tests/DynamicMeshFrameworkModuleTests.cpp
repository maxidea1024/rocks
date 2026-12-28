#include <Core/Memory/SystemAllocator.h>
#include <DynamicMeshFramework/DynamicMeshActor.generated.h>
#include <DynamicMeshFramework/DynamicMeshBlock.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshFrameworkModule.h>
#include <DynamicMeshFramework/DynamicMeshSimpleCollision.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 모듈 형식 등록 시험이다(Docs/Design/DynamicMesh 6.3절).
using namespace rocks;
namespace dynamic_mesh_framework_module_tests_file {

TEST(DynamicMeshFrameworkModule_RegistersItsTypes) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterDynamicMeshFrameworkTypes(registration));
    CHECK(types.AcquireValueType(TypeIdOf<DynamicMeshBlock>(), TypeKind::Struct));
    CHECK(types.AcquireValueType(TypeIdOf<DynamicMeshSimpleCollision>(), TypeKind::Struct));
    CHECK(types.Acquire(ObjectTypeIdOf<DynamicMeshComponent>()));
    CHECK(types.Acquire(ObjectTypeIdOf<DynamicMeshActor>()));
}

} // namespace dynamic_mesh_framework_module_tests_file
