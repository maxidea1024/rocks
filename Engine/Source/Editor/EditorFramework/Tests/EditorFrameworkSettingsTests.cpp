#include "../Private/EditorFrameworkModule.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// EditorFramework 모듈이 등록하는 설정 시험이다. 설정 타입 둘이 같은 절(Branch·Section)을 쓰면 둘째
// 등록이 AlreadyExists로 실패하고 에디터가 시작하지 못한다. 타입마다 따로 도는 시험은 이 겹침을
// 보지 못하므로 모듈의 등록 함수를 그대로 부른다.
namespace editor_framework_settings_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId SettingsContext{0x454653455454ull, 1};

RegistryOptions OptionsOf(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

} // namespace

TEST(EditorFrameworkSettings_RegisterInOneContext) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    ObjectRegistry objects(allocator, types, SettingsContext, OptionsOf(names));
    REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
    {
        config::ConfigContext config(allocator, objects, config::ConfigContextOptions{});
        REQUIRE(config.Initialize());
        REQUIRE(EditorFrameworkModule::RegisterSettings(config));
        REQUIRE(config.Sync());

        // Tryout 절의 설정은 한 타입에 모여 있다.
        const void* found = config.FindSettings(GeneratedType<TryoutPlaySettings>::Id());
        REQUIRE(found != nullptr);
        const auto& tryout = *static_cast<const TryoutPlaySettings*>(found);
        CHECK(tryout.worldStreaming);
        CHECK(tryout.enableGameSound);
        CHECK(!tryout.gameGetsMouseControl && tryout.showMouseControlLabel);
        CHECK(tryout.mouseControlLabelPosition == TryoutMouseHintPosition::TopLeft);
    }

    CHECK(objects.Shutdown(objects.OwnerAccess()));
    CHECK(registration.Unregister());
    CHECK(names.Shutdown());
    CHECK(types.Shutdown());
}

} // namespace editor_framework_settings_tests_file
