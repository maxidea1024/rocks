#pragma once

#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/ControlMixProfiles.h>
#include <EngineAudio/EngineAudioTypes.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 컨트롤 믹스 프로필 시험의 설정 문맥이다(Docs/Design/AudioSystem 3.65.3절). 엔진 시험과 편집기
// 시험이 함께 쓴다.
namespace rocks::control_mix_profile_test {

// 사용자 폴더가 있는 설정 문맥이다. 폴더는 시험이 끝나면 지운다.
struct ProfileConfig {
    ProfileConfig() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {0x434d5046ull, 1}, OptionsOf(names)), user(allocator) {
        REQUIRE(names.Initialize() && tree.Make());
        REQUIRE(RegisterWorldTypes(registration) && RegisterEngineAudioTypes(registration));
        user = tree.Path(allocator, "User");
        Reopen();
    }

    ~ProfileConfig() noexcept {
        context = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions OptionsOf(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    // 문맥을 새로 만들어 저장한 사용자 파일을 다시 읽는다.
    void Reopen() noexcept {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = "Game";
        options.userDataDir = user.View();
        Reopen(options);
    }

    void Reopen(config::ConfigContextOptions options) noexcept {
        context = nullptr;
        options.releaseRules = false;
        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(made);
        context = Move(made.Value());
        REQUIRE(context->Initialize());
        REQUIRE(RegisterEngineAudioSettings(*context));
        REQUIRE(RegisterControlMixProfileSettings(*context));
        REQUIRE(config::LoadConfigFiles(*context, platform::PhysicalFileSystem()));
        REQUIRE(context->Sync());
        REQUIRE(context->CompleteStartup());
    }

    Result<void> Store(AssetId mix, uint32 index,
                       Span<const ControlMixProfileStage> stages) noexcept {
        return StoreControlMixProfile(*context, platform::PhysicalFileSystem(), mix, index, stages);
    }

    Result<void> Erase(AssetId mix, uint32 index) noexcept {
        return EraseControlMixProfile(*context, platform::PhysicalFileSystem(), mix, index);
    }

    const ControlMixProfile* Find(AssetId mix, uint32 index) const noexcept {
        return FindControlMixProfile(*context, mix, index);
    }

    // 단계 하나인 프로필의 목표다(없거나 단계 수가 다르면 -1).
    float OnlyValue(AssetId mix, uint32 index) const noexcept {
        const ControlMixProfile* profile = Find(mix, index);
        return profile != nullptr && profile->stages.Size() == 1 ? profile->stages[0].value : -1.0f;
    }

    SystemAllocator allocator;
    test::config::ScratchTree tree;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    String user;
    UniquePtr<config::ConfigContext> context;
};

} // namespace rocks::control_mix_profile_test
