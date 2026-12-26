#include "ScriptAssetIndexScene.h"
#include "ScriptLevelHooksTestSupport.h"

#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Projects/ProjectPluginSet.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptLevelHooks/ScriptCookScripts.h>

// asset-cook의 Sparks 재료 시험이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D7·R1·R3·
// R7): 정상 프로그램은 anchor Registry에 한 번 묶여 클래스가 한 번 등록되고, TypeRegistry에
// 임시 Registry binder가 걸리며(54-EI11.ko.md 54.3절) 키 공급이 있다. 레벨마다의 Bind·Release는
// 등록·retired 수를 바꾸지 않는다. 프로그램이 없거나 링크가 거부되면 Start는 성공하고 원인 Error가
// 하나이며 binder는 host 없이 걸린다. 에셋 리터럴은 저작 색인으로 링크된다(51장 ea-D6).
using namespace rocks;
using namespace rocks::test::script_level_hooks;
using asset_test::FixedId;
using reflection_fixture::CallTarget;
using rocks::test::script_world::Logs;

namespace script_cook_scripts_tests_file {

namespace {

// 사전 원천이 없는 엔진 폴더다(폴더 이름만 — 없는 Config 폴더는 건너뛴다).
constexpr StringView NoEngineDirectory = "rocks-level-hooks-no-engine";

// 저작 색인과 쿠킹 재료 한 벌이다.
struct CookScene {
    explicit CookScene(HookTypes& types) noexcept
        : assets(types.env.allocator), scripts(types.env.allocator) {
    }

    Result<void> Start(HookTypes& types, StringView programFile) noexcept {
        if (!assets.Rebuild()) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        return scripts.Start(programFile, NoEngineDirectory, StringView(), ProjectPluginSet(),
                             assets.Index(), types.env.types, nullptr);
    }

    AssetIndexScene assets;
    ScriptCookScripts scripts;
};

// 쿠킹 스레드 노릇이다: 자기 번호를 알리고 release를 기다린 뒤 임시 Registry를 묶어 Probe를
// 만들고 푼다.
struct CookThread {
    static void Run(void* context) noexcept {
        auto& cook = *static_cast<CookThread*>(context);
        cook.id = platform::CurrentThreadId();
        cook.entered.Signal();
        static_cast<void>(cook.release.Wait());
        Allocator& allocator = cook.types->env.allocator;
        ObjectRegistry registry(allocator, cook.types->env.types, {HookContextHigh, 301});
        cook.bound = cook.binder->Bind(registry).IsOk();
        cook.scored = cook.bound && NewProbeScores(registry, 2, allocator);
        cook.closed = registry.Shutdown(registry.OwnerAccess()).IsOk();
        if (cook.bound) {
            cook.binder->Release(registry);
        }
    }

    HookTypes* types = nullptr;
    const ScriptRegistryBinder* binder = nullptr;
    platform::ManualResetEvent entered{};
    platform::ManualResetEvent release{};
    uint64 id = 0;
    bool bound = false;
    bool scored = false;
    bool closed = false;
};

} // namespace

// 정상 프로그램: Start가 클래스를 한 번 등록하고 TypeRegistry에 binder가 걸리며 키 공급이 있다.
// 레벨 셋을 Bind·Release해도 등록·retired 수가 그대로이고(합류만 한다) 각 Registry에 Probe를 만들
// 수 있다. 두 번째 Start는 WrongContext이고, 재료가 없어지면 등록이 해제되고 binder가 빠진다.
TEST(ScriptCookScripts_AnchorRegistersOnce) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "anchor", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    AssetIndexScene assets(types.env.allocator);
    REQUIRE(assets.Rebuild());
    const uint32 before = types.env.types.Stats().registeredTypes;
    {
        ScriptCookScripts scripts(types.env.allocator);
        REQUIRE(scripts.Start(program.ListPath(), NoEngineDirectory, StringView(),
                              ProjectPluginSet(), assets.Index(), types.env.types, nullptr));
        REQUIRE(scripts.Host() != nullptr);
        REQUIRE(scripts.Binder() != nullptr);
        CHECK(scripts.KeySource() != nullptr);
        CHECK(scripts.Binder()->Host() == scripts.Host());
        CHECK(types.env.types.GetTemporaryRegistryBinder() == scripts.Binder());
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
                  .Start(program.ListPath(), NoEngineDirectory, StringView(), ProjectPluginSet(),
                         assets.Index(), types.env.types, nullptr)
                  .Error() == ErrorCode::WrongContext);
        CHECK(ErrorsAre(logs, 1));
    }

    CHECK(types.env.types.Stats().registeredTypes == before);
    CHECK(types.env.types.GetTemporaryRegistryBinder() == nullptr);
}

// 프로그램 목록이 없으면 Start는 성공하고 원인 Error가 하나다. binder는 걸리지만 host가
// 없고 키 공급이 없다.
TEST(ScriptCookScripts_MissingProgram) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    CookScene scene(types);
    REQUIRE(scene.Start(types, "rocks-level-hooks-missing/Program.sparkprogram.json"));
    CHECK(scene.scripts.Host() == nullptr);
    CHECK(scene.scripts.KeySource() == nullptr);
    REQUIRE(scene.scripts.Binder() != nullptr);
    CHECK(scene.scripts.Binder()->Host() == nullptr);
    CHECK(types.env.types.GetTemporaryRegistryBinder() == scene.scripts.Binder());
    CHECK(logs.Contains("could not be opened for cooking"));
    CHECK(ErrorsAre(logs, 1));
}

// 링크 거부: 액션 리터럴(사전 원천 없음)과 색인에 없는 경로의 에셋 리터럴은 사유가 든 Error
// 하나다. 둘 다 binder는 host가 없고 등록이 남지 않는다.
TEST(ScriptCookScripts_LinkFailure) {
    struct Case {
        const char* tag;
        StringView program;
        StringView manifest;
        StringView reason;
    };
    const Case cases[] = {
        {"actions", ActionProgram, ActionManifest, "Jump"},
        {"assets", AssetProgram, AssetManifest, "no asset has the path '/Game/P1'"},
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
            CHECK(scene.scripts.Binder()->Host() == nullptr);
            CHECK(types.env.types.GetTemporaryRegistryBinder() == scene.scripts.Binder());
            CHECK(types.env.types.Stats().registeredTypes == before);
            CHECK(logs.Contains("could not be linked for cooking"));
            CHECK(logs.Contains(refused.reason));
            CHECK(ErrorsAre(logs, 1));
        }

        CHECK(types.env.types.Stats().registeredTypes == before);
    }
}

// 에셋 리터럴(51장 ea-D6): 색인에 있는 에셋이면 AssetManager 없이 링크되고, 레벨 Registry에 만든
// 객체의 기본값이 그 에셋 id다. 타입이 다른 에셋이면 원인 Error 하나이고 host가 없다.
TEST(ScriptCookScripts_AssetLiterals) {
    constexpr uint64 PackAsset = 6201;
    constexpr uint64 OtherAsset = 6202;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "asset-literals", AssetProgram, AssetManifest);
    REQUIRE(program.written);
    {
        Logs logs;
        CookScene scene(types);
        REQUIRE(scene.assets.Add<asset_fixture::ScriptPack>(types.env, "P1.rasset", PackAsset));
        REQUIRE(scene.Start(types, program.ListPath()));
        REQUIRE(scene.scripts.Host() != nullptr);
        CHECK(scene.scripts.KeySource() != nullptr);
        ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 200});
        REQUIRE(scene.scripts.Binder()->Bind(registry));
        {
            auto packed = registry.NewObject<CallTarget>(registry.OwnerAccess(), PackedType);
            REQUIRE(packed);
            FieldValue value(types.env.allocator);
            const PathStep step{PackId};
            REQUIRE(PathRead(registry, registry.OwnerAccess(), packed.Value().Handle(),
                             PropertyPath{Span<const PathStep>(&step, 1)}, value));
            CHECK(value.kind == ValueKind::SoftObjectReference);
            CHECK(value.guid == FixedId(PackAsset).value);
        }

        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        scene.scripts.Binder()->Release(registry);
        CHECK(ErrorsAre(logs, 0));
    }

    Logs logs;
    CookScene scene(types);
    REQUIRE(scene.assets.Add<asset_fixture::EditableAsset>(types.env, "P1.rasset", OtherAsset));
    REQUIRE(scene.Start(types, program.ListPath()));
    CHECK(scene.scripts.Host() == nullptr);
    CHECK(logs.Contains("the asset at path '/Game/P1' is not of the literal's type"));
    CHECK(ErrorsAre(logs, 1));
}

// 묶는 스레드(54-EI11.ko.md 54.6절 11b-D5): 쿠킹 스레드를 정하면 그 스레드의 Bind만 받고, 만든
// 스레드의 Bind는 거절한다. Start 전에는 정할 수 없고, 묶인 Registry가 있으면 바꿀 수 없다.
TEST(ScriptCookScripts_BindThread) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "bind-thread", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    CookScene scene(types);
    CHECK(scene.scripts.SetBindThread(platform::CurrentThreadId()).Error() ==
          ErrorCode::WrongContext);
    REQUIRE(scene.Start(types, program.ListPath()));
    REQUIRE(scene.scripts.Binder() != nullptr);

    CookThread cook{&types, scene.scripts.Binder()};
    platform::Thread thread;
    REQUIRE(thread.Start(&CookThread::Run, &cook) == platform::ThreadStatus::Success);
    const bool entered = cook.entered.Wait() == platform::WaitResult::Signaled;
    const auto moved = scene.scripts.SetBindThread(cook.id);
    ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 300});
    const auto refused = scene.scripts.Binder()->Bind(registry);
    cook.release.Signal();
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(entered);
    CHECK(moved.IsOk());
    CHECK(refused.Error() == ErrorCode::WrongContext);
    CHECK(logs.Contains("off its bind thread"));
    CHECK(cook.bound);
    CHECK(cook.scored);
    CHECK(cook.closed);
    CHECK(scene.scripts.Binder()->BoundCount() == 0);

    // 다시 만든 스레드로 돌린다.
    REQUIRE(scene.scripts.SetBindThread(platform::CurrentThreadId()));
    REQUIRE(scene.scripts.Binder()->Bind(registry));
    CHECK(scene.scripts.SetBindThread(cook.id).Error() == ErrorCode::InvalidArgument);
    CHECK(NewProbeScores(registry, 2, types.env.allocator));
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    scene.scripts.Binder()->Release(registry);
}

// 에셋 답 비교(54.6절 11b-D3): 리터럴이 가리키는 에셋의 id나 타입이 시작할 때와 다르면 참이다.
// 링크가 거부된 프로그램도 답하므로 에셋이 생기면 다시 시작해 링크된다. 리터럴이 쓰지 않는 에셋은
// 답을 바꾸지 않는다.
TEST(ScriptCookScripts_AssetAnswers) {
    constexpr uint64 PackAsset = 6221;
    constexpr uint64 UnusedAsset = 6222;
    constexpr uint64 OtherPack = 6223;
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "asset-answers", AssetProgram, AssetManifest);
    REQUIRE(program.written);
    AssetIndexScene assets(types.env.allocator);
    REQUIRE(assets.Rebuild());
    auto start = [&](ScriptCookScripts& scripts) noexcept {
        return scripts.Start(program.ListPath(), NoEngineDirectory, StringView(),
                             ProjectPluginSet(), assets.Index(), types.env.types, nullptr);
    };
    auto changed = [](const ScriptCookScripts& scripts) noexcept {
        const auto answered = scripts.AssetAnswersChanged();
        return answered && answered.Value();
    };
    {
        ScriptCookScripts scripts(types.env.allocator);
        CHECK(!changed(scripts));
        REQUIRE(start(scripts));
        CHECK(scripts.Host() == nullptr);
        CHECK(!changed(scripts));
        REQUIRE(assets.Add<asset_fixture::ScriptPack>(types.env, "Unused.rasset", UnusedAsset));
        REQUIRE(assets.Rebuild());
        CHECK(!changed(scripts));
        REQUIRE(assets.Add<asset_fixture::ScriptPack>(types.env, "P1.rasset", PackAsset));
        REQUIRE(assets.Rebuild());
        CHECK(changed(scripts));
    }

    CHECK(ErrorsAre(logs, 1));
    {
        ScriptCookScripts scripts(types.env.allocator);
        REQUIRE(start(scripts));
        CHECK(scripts.Host() != nullptr);
        CHECK(!changed(scripts));
        assets.project.files.Remove("P1.rasset");
        REQUIRE(assets.Rebuild());
        CHECK(changed(scripts));
        REQUIRE(assets.Add<asset_fixture::ScriptPack>(types.env, "P1.rasset", OtherPack));
        REQUIRE(assets.Rebuild());
        CHECK(changed(scripts));
    }

    CHECK(ErrorsAre(logs, 1));
}

// 닫기(54.6절 11b-D6): 묶인 임시 Registry가 있으면 Busy이고 아무것도 바꾸지 않는다. 풀고 다시
// 부르면 등록과 binder가 없어진다. 두 번 닫아도 된다.
TEST(ScriptCookScripts_CloseWhileBound) {
    Logs logs;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "close-bound", ProbeProgram, ProbeManifest);
    REQUIRE(program.written);
    const uint32 before = types.env.types.Stats().registeredTypes;
    CookScene scene(types);
    REQUIRE(scene.Start(types, program.ListPath()));
    const ScriptRegistryBinder* const binder = scene.scripts.Binder();
    REQUIRE(binder != nullptr);
    ObjectRegistry registry(types.env.allocator, types.env.types, {HookContextHigh, 310});
    REQUIRE(binder->Bind(registry));
    CHECK(scene.scripts.Close().Error() == ErrorCode::Busy);
    CHECK(logs.Contains("1 temporary registries are still bound"));
    CHECK(scene.scripts.Binder() == binder);
    CHECK(scene.scripts.Host() != nullptr);
    CHECK(scene.scripts.KeySource() != nullptr);
    CHECK(types.env.types.GetTemporaryRegistryBinder() == binder);
    CHECK(NewProbeScores(registry, 2, types.env.allocator));
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binder->Release(registry);

    REQUIRE(scene.scripts.Close());
    CHECK(scene.scripts.Binder() == nullptr);
    CHECK(scene.scripts.Host() == nullptr);
    CHECK(scene.scripts.KeySource() == nullptr);
    CHECK(types.env.types.GetTemporaryRegistryBinder() == nullptr);
    CHECK(types.env.types.Stats().registeredTypes == before);
    CHECK(scene.scripts.Close().IsOk());
    // 닫은 객체는 다시 시작하지 않는다.
    CHECK(scene.Start(types, program.ListPath()).Error() == ErrorCode::WrongContext);
    CHECK(ErrorsAre(logs, 2));
}

// 실을 프로그램의 에셋(Docs/Design/SparksRelease.ko.md 4.1절): 모든 프로그램의 리터럴(Soft 포함)이
// Guid 순으로 중복 없이 모인다. 색인에 없는 경로는 모듈과 경로를 말하는 실패다. Start 전과 두
// 번째는 WrongContext다.
TEST(ScriptCookScripts_ProgramAssets) {
    constexpr uint64 PackAsset = 6211;
    HookTypes types;
    REQUIRE(types.prepared);
    HookProgram program(types, "program-assets", AssetProgram, AssetManifest);
    REQUIRE(program.written);
    StringBuilder<256> reason(types.env.allocator);
    auto loaded = ScriptProgram::Load(platform::PhysicalFileSystem(), program.ListPath(), reason);
    REQUIRE(loaded);
    const ScriptProgram* const shipped[] = {loaded.Value().Get(), loaded.Value().Get()};
    {
        CookScene scene(types);
        CHECK(scene.scripts.AddPrograms(shipped, reason).Error() == ErrorCode::WrongContext);
        REQUIRE(scene.assets.Add<asset_fixture::ScriptPack>(types.env, "P1.rasset", PackAsset));
        REQUIRE(scene.Start(types, program.ListPath()));
        CHECK(scene.scripts.ProgramAssets().IsEmpty());
        REQUIRE(scene.scripts.AddPrograms(shipped, reason));
        REQUIRE(scene.scripts.ProgramAssets().Size() == 1);
        CHECK(scene.scripts.ProgramAssets()[0] == FixedId(PackAsset));
        CHECK(scene.scripts.AddPrograms(shipped, reason).Error() == ErrorCode::WrongContext);
    }

    Logs logs;
    CookScene missing(types);
    REQUIRE(missing.Start(types, program.ListPath()));
    reason.Clear();
    CHECK(missing.scripts.AddPrograms(shipped, reason).Error() == ErrorCode::NotFound);
    CHECK(reason.View() == "the Sparks module 'Main' uses the asset '/Game/P1', which is not in "
                           "the project");
    CHECK(ErrorsAre(logs, 1));
}

} // namespace script_cook_scripts_tests_file
