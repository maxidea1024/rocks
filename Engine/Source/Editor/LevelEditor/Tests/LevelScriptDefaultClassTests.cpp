#include "../Private/LevelScript/LevelScriptDefaultClass.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameplayClassesSettings.generated.h>
#include <Gameplay/GameplayClassesSettings.h>
#include <Gameplay/LocalPlayer.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/World.h>

// 새 레벨 스크립트의 기반 클래스 설정 시험이다(Docs/Design/LevelScript LD20 — LS4c2): 빈 값, none,
// 도구 이름, TypeId 텍스트, 없는 이름, 레벨 스크립트가 아닌 클래스, 설정 미등록.
using namespace rocks;
using editor::ReadDefaultLevelScriptClass;

namespace level_script_default_class_tests_file {

namespace {

constexpr ContextId DefaultClassConfigContext{0x4c534443ull, 1};

// 도구 이름이 없는 파생이다(TypeId 텍스트로만 가리킨다).
class CustomDefaultLevelScript final : public LevelScript {
    ROCKS_NATIVE_TYPE(CustomDefaultLevelScript, LevelScript, 0x5e1b7c904af2d386ull,
                      0xb07d2e6a18c5f493ull)

public:
    explicit CustomDefaultLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }
};

RegistryOptions DefaultClassRegistryOptions(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

struct DefaultClassBench {
    explicit DefaultClassBench(bool registerSettings) noexcept
        : types(allocator), modules(types, allocator), names(allocator),
          objects(allocator, types, DefaultClassConfigContext, DefaultClassRegistryOptions(names)) {
        REQUIRE(names.Initialize());
        REQUIRE(RegisterWorldTypes(modules));
        REQUIRE(RegisterGameplayTypes(modules));
        auto custom = RegisterNativeClass<CustomDefaultLevelScript>(types);
        REQUIRE(custom);
        customToken = custom.Value();
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        if (registerSettings) {
            REQUIRE(config->RegisterSettings<GameplayClassesSettings>());
        }

        REQUIRE(config->Sync());
    }

    ~DefaultClassBench() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(types.Unregister(customToken));
        CHECK(modules.Unregister());
        CHECK(names.Shutdown());
    }

    bool Set(StringView name) noexcept {
        StringBuilder<> text(allocator);
        return text.TryAppendFormat("{{\"DefaultClasses\":{{\"defaultLevelScriptClass\":\"{}\"}}}}",
                                    name) &&
               config->ReplaceLayerText(config::ConfigLayer::Session, "probe", "Engine", "<test>",
                                        text.View()) &&
               config->Sync();
    }

    bool Reads(TypeId expected) noexcept {
        auto read = ReadDefaultLevelScriptClass(*config, types);
        return read && read.Value() == expected;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    ObjectRegistry objects;
    TypeRegistrationToken customToken{};
    UniquePtr<config::ConfigContext> config;
};

} // namespace

TEST(LevelScriptDefaultClass_ReadsTheProjectSetting) {
    DefaultClassBench bench(true);
    // 빈 값과 none은 LevelScript다.
    CHECK(bench.Reads(ObjectTypeIdOf<LevelScript>()));
    REQUIRE(bench.Set("none"));
    CHECK(bench.Reads(ObjectTypeIdOf<LevelScript>()));
    REQUIRE(bench.Set("LevelScript"));
    CHECK(bench.Reads(ObjectTypeIdOf<LevelScript>()));
    // TypeId 텍스트다.
    REQUIRE(bench.Set("5e1b7c904af2d386b07d2e6a18c5f493"));
    CHECK(bench.Reads(ObjectTypeIdOf<CustomDefaultLevelScript>()));
}

TEST(LevelScriptDefaultClass_SaysWhyItCannotBeRead) {
    DefaultClassBench bench(true);
    ClassReferenceTextFailure why{};
    REQUIRE(bench.Set("NoSuchLevelScript"));
    CHECK(ReadDefaultLevelScriptClass(*bench.config, bench.types, &why).Error() ==
          ErrorCode::NotFound);
    CHECK(why == ClassReferenceTextFailure::UnknownClass);
    REQUIRE(bench.Set("Actor"));
    CHECK(ReadDefaultLevelScriptClass(*bench.config, bench.types, &why).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(why == ClassReferenceTextFailure::NotDerived);

    DefaultClassBench unregistered(false);
    CHECK(ReadDefaultLevelScriptClass(*unregistered.config, unregistered.types, &why).Error() ==
          ErrorCode::NotFound);
    CHECK(why == ClassReferenceTextFailure::None);
}

} // namespace level_script_default_class_tests_file
