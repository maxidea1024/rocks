#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ShaderCompiler/ModuleShaderCookRegistrySource.h>
#include <TestSupport/Test.h>

// 정적 모듈 표로 새 로더를 만드는 시험이라 Monolithic에서만 돈다(Docs/Design/BuildTargets 3.8절
// BS8e).
#if ROCKS_MONOLITHIC
namespace module_shader_cook_registry_source_tests {

using namespace rocks;

// 셰이더 타입 모듈이 등록부보다 먼저 시작했으면 그 타입이 쿠킹에서 조용히 빠지지 않고 실패한다
// (Docs/Design/BuildTargets 3.10절 4항).
TEST(ModuleShaderCookRegistrySource_ModuleStartedTooEarlyFails) {
    SystemAllocator allocator;
    auto created = ModuleLoader::TryCreate(allocator, GeneratedModuleTable());
    REQUIRE(created);
    UniquePtr<ModuleLoader> modules = Move(created.Value());
    REQUIRE(modules->Load("RenderBase").IsOk());
    {
        shader::ModuleShaderCookRegistrySource source(allocator, *modules);
        CHECK(source.Acquire().Error() == ErrorCode::DependencyFailed);
        CHECK(source.Problem().StartsWith("module RenderBase started"));
        CHECK(modules->Services().Find<shader::ShaderTypeRegistry>() == nullptr);
    }

    modules->ShutdownGroup(ModuleGroup::Process);
}

} // namespace module_shader_cook_registry_source_tests
#endif
