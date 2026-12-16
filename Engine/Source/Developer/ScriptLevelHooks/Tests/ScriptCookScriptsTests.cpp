#include "ScriptLevelHooksTestSupport.h"

#include <AssetRuntime/AssetTypeHooks.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <ScriptLevelHooks/ScriptCookScripts.h>

// asset-cook의 Sparks 재료 시험이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D7·R1·R3·
// R7): 정상 프로그램은 anchor Registry에 한 번 묶여 클래스가 한 번 등록되고, LevelAsset hook 표에서
// binder를 찾을 수 있으며 키 공급이 있다. 레벨마다의 Bind·Release는 등록·retired 수를 바꾸지
// 않는다. 프로그램이 없거나 링크가 거부되면 Start는 성공하고 원인 Error가 하나이며 binder는 host
// 없이 걸린다.
using namespace rocks;
using namespace rocks::test::script_level_hooks;
using reflection_fixture::CallTarget;
using rocks::test::script_world::Logs;

namespace script_cook_scripts_tests_file {

namespace {

// 사전 원천이 없는 엔진 폴더다(폴더 이름만 — 없는 Config 폴더는 건너뛴다).
constexpr StringView NoEngineDirectory = "rocks-level-hooks-no-engine";

// hook 표와 쿠킹 재료 한 벌이다. 재료가 hook 표보다 먼저 없어진다.
struct CookScene {
    explicit CookScene(HookTypes& types) noexcept
        : hooks(types.env.allocator, types.env.types), scripts(types.env.allocator) {
    }

    Result<void> Start(HookTypes& types, StringView programFile) noexcept {
        return scripts.Start(programFile, NoEngineDirectory, StringView(), types.env.types, nullptr,
                             hooks);
    }

    const void* Extension() const noexcept {
        return hooks.FindExtension(GeneratedType<LevelAsset>::Id(),
                                   LevelScriptRegistryBinderExtension);
    }

    AssetTypeHookTable hooks;
    ScriptCookScripts scripts;
};

} // namespace

// 정상 프로그램: Start가 클래스를 한 번 등록하고 hook 표에 binder가 있으며 키 공급이 있다. 레벨
// 셋을 Bind·Release해도 등록·retired 수가 그대로이고(합류만 한다) 각 Registry에 Probe를 만들 수
// 있다. 두 번째 Start는 WrongContext이고, 재료가 없어지면 등록이 해제되고 hook 표 확장이 빠진다.
TEST(ScriptCookScripts_AnchorRegistersOnce) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "anchor", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    AssetTypeHookTable hooks(types.env.allocator, types.env.types);
    const uint32 before = types.env.types.Stats().registeredTypes;
    {
        ScriptCookScripts scripts(types.env.allocator);
        REQUIRE(scripts.Start(program.ListPath(), NoEngineDirectory, StringView(), types.env.types,
                              nullptr, hooks));
        REQUIRE(scripts.Host() != nullptr);
        REQUIRE(scripts.Binder() != nullptr);
        CHECK(scripts.KeySource() != nullptr);
        CHECK(scripts.Binder()->Get() == scripts.Binder());
        CHECK(hooks.FindExtension(GeneratedType<LevelAsset>::Id(),
                                  LevelScriptRegistryBinderExtension) == scripts.Binder());
        const TypeStats anchored = types.env.types.Stats();
        CHECK(anchored.registeredTypes == before + 1);
        for (uint64 level = 1; level <= 3; ++level) {
            ObjectRegistry registry(types.env.allocator, types.env.types,
                                    {HookContextHigh, 100 + level});
            REQUIRE(scripts.Binder()->Bind(registry));
            CHECK(NewProbeScores(registry, 2, types.env.allocator));
            REQUIRE(registry.Shutdown(registry.OwnerAccess()));
            scripts.Binder()->Release(registry);
            const TypeStats after = types.env.types.Stats();
            CHECK(after.registeredTypes == anchored.registeredTypes);
            CHECK(after.retiredTypes == anchored.retiredTypes);
            CHECK(after.retiredLeases == anchored.retiredLeases);
        }

        CHECK(scripts
                  .Start(program.ListPath(), NoEngineDirectory, StringView(), types.env.types,
                         nullptr, hooks)
                  .Error() == ErrorCode::WrongContext);
        CHECK(ErrorsAre(logs, 1));
    }

    CHECK(types.env.types.Stats().registeredTypes == before);
    CHECK(hooks.FindExtension(GeneratedType<LevelAsset>::Id(),
                              LevelScriptRegistryBinderExtension) == nullptr);
}

// 프로그램 목록이 없으면 Start는 성공하고 원인 Error가 하나다. binder는 hook 표에 걸리지만 host가
// 없고(Get() null) 키 공급이 없다.
TEST(ScriptCookScripts_MissingProgram) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    CookScene scene(types);
    REQUIRE(scene.Start(types, "rocks-level-hooks-missing/Program.sparkprogram.json"));
    CHECK(scene.scripts.Host() == nullptr);
    CHECK(scene.scripts.KeySource() == nullptr);
    REQUIRE(scene.scripts.Binder() != nullptr);
    CHECK(scene.scripts.Binder()->Get() == nullptr);
    CHECK(scene.Extension() == scene.scripts.Binder());
    CHECK(logs.Contains("could not be opened for cooking"));
    CHECK(ErrorsAre(logs, 1));
}

// 링크 거부: 액션 리터럴(사전 원천 없음)은 원인 Error 하나이고 에셋 리터럴이 아니라는 표시가 없다.
// 에셋 리터럴(쿠킹에는 AssetManager가 없다)은 EI6f3b4 표시를 붙인다. 둘 다 binder는 host가 없고
// 등록이 남지 않는다.
TEST(ScriptCookScripts_LinkFailure) {
    struct Case {
        const char* tag;
        StringView program;
        StringView manifest;
        bool assets;
    };
    const Case cases[] = {
        {"actions", ActionProgram, ActionManifest, false},
        {"assets", AssetProgram, AssetManifest, true},
    };
    for (const Case& refused : cases) {
        Logs logs;
        HookTypes types;
        REQUIRE(types.prepared);
        HookProgram program(types, refused.tag, refused.program, refused.manifest);
        REQUIRE(program.written);
        const uint32 before = types.env.types.Stats().registeredTypes;
        {
            CookScene scene(types);
            REQUIRE(scene.Start(types, program.ListPath()));
            CHECK(scene.scripts.Host() == nullptr);
            CHECK(scene.scripts.KeySource() == nullptr);
            REQUIRE(scene.scripts.Binder() != nullptr);
            CHECK(scene.scripts.Binder()->Get() == nullptr);
            CHECK(scene.Extension() == scene.scripts.Binder());
            CHECK(types.env.types.Stats().registeredTypes == before);
            CHECK(logs.Contains("could not be linked for cooking"));
            CHECK(logs.Contains("asset literals are not supported when cooking yet") ==
                  refused.assets);
            CHECK(ErrorsAre(logs, 1));
        }

        CHECK(types.env.types.Stats().registeredTypes == before);
    }
}

} // namespace script_cook_scripts_tests_file
