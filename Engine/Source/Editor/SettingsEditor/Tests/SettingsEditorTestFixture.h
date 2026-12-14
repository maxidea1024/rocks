#pragma once

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <SettingsEditor/SettingsEditor.module.generated.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/SettingsEditorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 설정 화면 시험 fixture다(Docs/Design/RocksStrata 31장 31.5): 형식
// 등록부(WorldTestFixtures·SettingsEditor 형식 — 설정 시험 struct 셋)·Name pool·config 객체
// Registry와 config 문맥이다. 시험 struct
// 넷(SettingsProbeEditor·SettingsProbeRules·SettingsProbeRender·노출 필드 없는
// SettingsProbeHidden)을 등록해 둔다. 소멸 순서: 문맥
// (TypeLease) → Registry → 등록 → pool → 형식.
namespace rocks::settings_editor_test {

inline RegistryOptions MakeRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

struct SettingsFixture {
    explicit SettingsFixture(const config::ConfigContextOptions& options = {}) noexcept
        : types(allocator), registration(types, allocator), editorRegistration(types, allocator),
          names(allocator), objects(allocator, types, {0x53455454, 1}, MakeRegistryOptions(names)) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(registration));
        REQUIRE(generated::SettingsEditor::RegisterModuleTypes(editorRegistration));
        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeEditor>());
        REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeRules>());
        REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeRender>());
        REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeHidden>());
        REQUIRE(config->Sync());
    }

    ~SettingsFixture() noexcept {
        config = nullptr;
        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        CHECK(editorRegistration.Unregister());
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    // 설정 화면 대리 클래스(SettingsSectionObject)다 — 세션이 같은 형식 등록부를 쓴다.
    ModuleRegistration editorRegistration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace rocks::settings_editor_test
