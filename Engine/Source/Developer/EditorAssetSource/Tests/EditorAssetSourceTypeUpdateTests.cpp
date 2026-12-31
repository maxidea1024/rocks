#include "EditorAssetSourceThreadSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <CurveAssetsTestFixtures/CurveAssetsTestFixtures.module.generated.h>
#include <EditorAssetSource/EditorSourceTypeUpdater.h>
#include <Object/ModuleRegistration.h>
#include <Platform/Clock.h>
#include <TestSupport/Test.h>

// 일을 넘기기 직전의 타입 맞추기 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.6절 11b-D2):
// 일마다 소유 스레드에서 한 번, 색인 스냅숏 뒤에 부르고 준비 스레드 번호를 준다. 실패하면 그 기록이
// 실패하고 다음 일에서 다시 부른다. 타입이 바뀌었으면(실패도) 클래스 기본값 표를 다시 만든다.
namespace rocks::test::editor_asset_source_type_update_tests_file {

using namespace rocks::editor_source_test;

// 받은 인자를 기록하고 다음 호출의 결과를 정해 두는 updater다.
class RecordingTypeUpdater final : public EditorSourceTypeUpdater {
public:
    explicit RecordingTypeUpdater(AssetEnv& env) noexcept
        : base(env.types, env.allocator), modules(env.types, env.allocator) {
        CHECK(RegisterCurveAssetsTypes(base).IsOk());
    }

    ~RecordingTypeUpdater() {
        CHECK(modules.Unregister().IsOk());
        CHECK(base.Unregister().IsOk());
    }

    // 다음 호출이 할 일이다.
    enum class Step : uint8 {
        Nothing,
        Register,
        Unregister
    };

    Result<bool> UpdateTypes(const AssetIndex& index, uint64 prepareThread) noexcept override {
        ++calls;
        lastIndex = &index;
        lastRevision = index.Revision();
        lastPrepareThread = prepareThread;
        lastCaller = platform::CurrentThreadId();
        const Step now = step;
        step = Step::Nothing;
        if (now == Step::Register) {
            CHECK(generated::CurveAssetsTestFixtures::RegisterModuleTypes(modules).IsOk());
        } else if (now == Step::Unregister) {
            CHECK(modules.Unregister().IsOk());
        }

        if (error != ErrorCode::None) {
            return Result<bool>::Failure(error);
        }

        return Result<bool>::Success(changed);
    }

    // 더하고 뺄 클래스(CurveSourceHolder)가 필드로 쓰는 타입이다.
    ModuleRegistration base;
    ModuleRegistration modules;
    Step step = Step::Nothing;
    bool changed = false;
    ErrorCode error = ErrorCode::None;
    uint32 calls = 0;
    const AssetIndex* lastIndex = nullptr;
    uint64 lastRevision = 0;
    uint64 lastPrepareThread = 0;
    uint64 lastCaller = 0;
};

// Thread 방식: 일마다 한 번이고 부르는 스레드는 소유 스레드, 준비 스레드 번호는 다른 스레드다.
// 색인은 이 일이 읽을 스냅숏(셸 색인이 바뀌면 새 판, 객체는 그대로)이다. 넘기지 않는 Tick과 뿌리가
// 없는 일은 부르지 않는다.
TEST(EditorAssetSource_TypeUpdateOncePerJob) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RecordingTypeUpdater updater(env);
    ThreadScene thread(env, "source-type-update");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    EditorAssetSourceConfig config = thread.Config();
    config.typeUpdater = &updater;
    REQUIRE(rig.Open(config));
    // Initialize와 할 일 없는 Tick은 부르지 않는다.
    CHECK(rig.source->Tick());
    CHECK(updater.calls == 0);

    const AssetPrepareHandle villain = CookOnThread(rig, VillainId);
    REQUIRE(villain.generation != 0);
    CHECK(updater.calls == 1);
    CHECK(updater.lastCaller == platform::CurrentThreadId());
    CHECK(updater.lastPrepareThread != 0);
    CHECK(updater.lastPrepareThread != platform::CurrentThreadId());
    const AssetIndex* const snapshot = updater.lastIndex;
    CHECK(snapshot != &thread.scene.project.index);
    CHECK(updater.lastRevision == thread.scene.project.index.Revision());

    const uint64 prepareThread = updater.lastPrepareThread;
    REQUIRE(thread.Reindex());
    const AssetPrepareHandle leaf = CookOnThread(rig, LeafId);
    REQUIRE(leaf.generation != 0);
    CHECK(updater.calls == 2);
    CHECK(updater.lastIndex == snapshot);
    CHECK(updater.lastRevision == thread.scene.project.index.Revision());
    CHECK(updater.lastPrepareThread == prepareThread);

    // 뿌리가 색인에서 없어졌다.
    auto gone = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(gone);
    thread.scene.project.files.Remove("Content/Leaf.rasset");
    REQUIRE(thread.Reindex());
    REQUIRE(rig.source->Tick());
    REQUIRE(HarvestThreadJob(*rig.source));
    CHECK(rig.client->Status(gone.Value()).state == AssetPrepareState::Failed);
    CHECK(updater.calls == 2);
    rig.client->Release(villain);
    rig.client->Release(leaf);
    rig.client->Release(gone.Value());
}

// Inline 방식은 지금 스레드가 준비 스레드고 색인은 셸 색인 그대로다.
TEST(EditorAssetSource_TypeUpdateInline) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RecordingTypeUpdater updater(env);
    SourceScene scene(env, "source-type-inline");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    EditorAssetSourceConfig config = scene.Config();
    config.typeUpdater = &updater;
    REQUIRE(rig.Open(config));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(updater.calls == 1);
    CHECK(updater.lastIndex == &scene.project.index);
    CHECK(updater.lastPrepareThread == platform::CurrentThreadId());
}

// 실패하면 그 기록이 그 오류로 실패하고 쿠킹하지 않는다. 다음 일에서 다시 부르고, 성공하면
// 쿠킹한다.
TEST(EditorAssetSource_TypeUpdateFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RecordingTypeUpdater updater(env);
    ThreadScene thread(env, "source-type-failure");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    EditorAssetSourceConfig config = thread.Config();
    config.typeUpdater = &updater;
    REQUIRE(rig.Open(config));
    updater.error = ErrorCode::Busy;
    SourceLogs logs;
    const AssetPrepareHandle refused = CookOnThread(rig, LeafId);
    REQUIRE(refused.generation != 0);
    CHECK(updater.calls == 1);
    CHECK(FailedAs(*rig.client, refused, ErrorCode::Busy, AssetDiagnosticCode::None, LeafId, 0));
    CHECK(thread.processor.Calls() == 0);
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of",
                     ErrorCodeName(ErrorCode::Busy)) == 1);
    rig.client->Release(refused);

    updater.error = ErrorCode::None;
    TestSink sink(env.allocator);
    const AssetPrepareHandle cooked = CookOnThread(rig, LeafId);
    REQUIRE(cooked.generation != 0);
    CHECK(updater.calls == 2);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, cooked));
    rig.client->Release(cooked);
}

// 타입이 바뀌었다고 답한 일만 클래스 기본값 표를 다시 만든다. 실패한 호출은 바뀐 것으로 보고 다음
// 성공에서 다시 만든다.
TEST(EditorAssetSource_TypeUpdateClassDefaults) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RecordingTypeUpdater updater(env);
    ThreadScene thread(env, "source-type-defaults");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    EditorAssetSourceConfig config = thread.Config();
    config.typeUpdater = &updater;
    REQUIRE(rig.Open(config));
    const usize before = EditorAssetSourceTestAccess::ClassDefaultRows(*rig.source);
    CHECK(before > 0);
    auto cook = [&rig]() noexcept {
        const AssetPrepareHandle handle = CookOnThread(rig, LeafId);
        const bool begun = handle.generation != 0;
        if (begun) {
            rig.client->Release(handle);
        }

        return begun;
    };

    // 더한 타입이 표에 든다.
    updater.step = RecordingTypeUpdater::Step::Register;
    updater.changed = true;
    REQUIRE(cook());
    const usize added = EditorAssetSourceTestAccess::ClassDefaultRows(*rig.source);
    CHECK(added > before);

    // 바뀌지 않았다고 답하면 표는 그대로다.
    updater.changed = false;
    REQUIRE(cook());
    CHECK(EditorAssetSourceTestAccess::ClassDefaultRows(*rig.source) == added);

    // 타입을 뺀 뒤 실패했다: 이번 일은 표를 만들지 않고, 다음 성공이 바뀜 없이도 다시 만든다.
    updater.step = RecordingTypeUpdater::Step::Unregister;
    updater.error = ErrorCode::Busy;
    REQUIRE(cook());
    CHECK(EditorAssetSourceTestAccess::ClassDefaultRows(*rig.source) == added);
    updater.error = ErrorCode::None;
    REQUIRE(cook());
    CHECK(EditorAssetSourceTestAccess::ClassDefaultRows(*rig.source) == before);
}

} // namespace rocks::test::editor_asset_source_type_update_tests_file
