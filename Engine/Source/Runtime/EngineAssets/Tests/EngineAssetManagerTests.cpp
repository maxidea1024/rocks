#include "../../AssetRuntime/Tests/PrepareTestSupport.h"
#include "EngineAssetsTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <EngineAssets/EngineAssetManager.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 엔진 규칙 AssetManager 만들기 시험이다(Docs/Design/AssetSystem 22.4.1 AS5e2 —
// CreateEngineAssetManager): 필수 칸 null 각각 InvalidArgument, 매니페스트 모드(로드·이름 pool·
// Registry 문맥 순번), 준비자 모드(AssetManager가 준비자에 묻는다), Initialize 오류 전달(프로필
// 다름 — out 그대로·준비자를 놓지 않음), 할당 실패. 장면은 로더 시험 장면(메모리 IO·손 worker)이다.
namespace rocks::test::engine_asset_manager_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_assets_test;

// Pump 되풀이 상한이다.
constexpr uint32 CreateSettleRounds = 64;
// EngineAssetManagerDesc의 필수 칸 수다(allocator·types·names·manifest·io·worker).
constexpr uint32 CreateRequiredFields = 6;
// 할당 실패 시도 수의 상한이다(넘으면 실패 지점이 끝나지 않는다 — 시험 실패).
constexpr uint64 CreateAttemptLimit = 10000;

// 로더 시험 장면 위의 생성 묶음이다: 1 → 2 Hard, 3은 따로. 소멸 순서는 AssetManager → 준비자 →
// 머리 → IO·worker → 장면이다(멤버 선언 역순).
struct CreateRig {
    explicit CreateRig(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), scene(sceneEnv), io(sceneEnv.allocator), worker(sceneEnv.allocator),
          header(sceneEnv.allocator) {
        scene.Add(1);
        scene.Add(2);
        scene.Add(3);
        scene.Hard(1, 2);
        preparer.scene = &scene;
        preparer.allocator = &sceneEnv.allocator;
    }

    bool Cook() noexcept {
        if (!scene.Cook() || !io.AddScene(scene)) {
            return false;
        }

        // 원천 매니페스트 머리처럼 항목이 없는 머리다(준비자 모드).
        FillManifestHeader(header);
        return true;
    }

    // 매니페스트 모드의 입력이다.
    EngineAssetManagerDesc Desc() noexcept {
        EngineAssetManagerDesc desc;
        desc.allocator = &env.allocator;
        desc.types = &env.types;
        desc.names = &env.names;
        desc.manifest = &scene.manifest;
        desc.cookedRoot = scene.root;
        desc.runtimeProfile = "Windows";
        desc.io = &io;
        desc.worker = &worker;
        return desc;
    }

    // 준비자 모드의 입력이다(머리만 — 항목은 준비자가 넘긴다).
    EngineAssetManagerDesc PreparerDesc() noexcept {
        EngineAssetManagerDesc desc = Desc();
        desc.manifest = &header;
        desc.preparer = &preparer;
        return desc;
    }

    // id를 요청하고 callback이 불릴 때까지 IO·worker·Pump를 되풀이한다. 그 lease를 쥔다.
    ErrorCode Load(uint64 id) noexcept {
        AssetRequest request;
        request.id = FixedId(id);
        auto ticket = manager->RequestAsset(request);
        if (!ticket) {
            return ticket.Error();
        }

        uint32 calls = 0;
        ErrorCode error = ErrorCode::Cancelled;
        auto callback = AssetReadyCallback::TryCreate(
            env.allocator,
            [this, &calls, &error](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
                ++calls;
                error = lease ? ErrorCode::None : lease.Error();
                if (lease) {
                    held = Move(lease.Value());
                }
            });
        if (!callback ||
            !manager->OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()))) {
            return ErrorCode::OutOfMemory;
        }

        for (uint32 round = 0; round < CreateSettleRounds && calls == 0; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump(AssetManagerPumpBudget{})) {
                return ErrorCode::Busy;
            }
        }

        return calls == 1 ? error : ErrorCode::NotReady;
    }

    AssetEnv& env;
    LoaderScene scene;
    TestPackageIo io;
    TestLoaderWorker worker;
    CookedManifest header;
    TestPreparer preparer;
    UniquePtr<AssetManager> manager;
    AssetLease held;
};

// 필수 칸(allocator·types·names·manifest·io·worker) 하나라도 null이면 InvalidArgument이고 out은
// 그대로(빈 값)다. 선택 칸(streamedIo·inFrame·preparer)은 null이어도 된다.
TEST(EngineAssets_CreateManagerRejectsNull) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateRig rig(env);
    REQUIRE(rig.Cook());
    for (uint32 field = 0; field < CreateRequiredFields; ++field) {
        EngineAssetManagerDesc desc = rig.Desc();
        switch (field) {
        case 0:
            desc.allocator = nullptr;
            break;
        case 1:
            desc.types = nullptr;
            break;
        case 2:
            desc.names = nullptr;
            break;
        case 3:
            desc.manifest = nullptr;
            break;
        case 4:
            desc.io = nullptr;
            break;
        default:
            desc.worker = nullptr;
            break;
        }

        AssetDiagnostic diagnostic;
        auto made = CreateEngineAssetManager(desc, rig.manager, &diagnostic);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK(rig.manager.Get() == nullptr);
    }

    REQUIRE(CreateEngineAssetManager(rig.Desc(), rig.manager, nullptr));
    CHECK(rig.manager.Get() != nullptr);
}

// 매니페스트 모드: 만들고 Initialize한 AssetManager가 out에 온다. 에셋 Registry는 desc 이름 pool을
// 쓰고, 표는 매니페스트 항목이며, 요청이 장면에서 로드된다. 만들 때마다 Registry 문맥이 다르다(둘이
// 같은 프로세스에 함께 있다).
TEST(EngineAssets_CreateManagerManifestMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateRig rig(env);
    REQUIRE(rig.Cook());
    REQUIRE(CreateEngineAssetManager(rig.Desc(), rig.manager, nullptr));
    CHECK(rig.manager->Registry().Names() == &env.names);
    CHECK(rig.manager->Loader().FindEntryIndex(FixedId(1)) != AssetLoaderNoEntry);
    CHECK(rig.Load(1) == ErrorCode::None);
    CHECK(rig.held.IsValid() && rig.held.Asset() == FixedId(1));
    CHECK(rig.preparer.begins == 0);

    // 둘째 AssetManager(같은 장면) — Registry 문맥 순번이 달라 함께 산다.
    CreateRig second(env);
    REQUIRE(second.Cook());
    REQUIRE(CreateEngineAssetManager(second.Desc(), second.manager, nullptr));
    CHECK(second.Load(3) == ErrorCode::None);
    rig.held = AssetLease();
    second.held = AssetLease();
}

// 준비자 모드: 머리만 있는 매니페스트와 준비자로 만들면 요청 앞에서 AssetManager가 준비자에 묻고
// (Begin), 준비자가 넘긴 항목으로 로드한다. 이름으로 찾기도 준비자에 먼저 묻는다.
TEST(EngineAssets_CreateManagerPreparerMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateRig rig(env);
    REQUIRE(rig.Cook());
    rig.preparer.Know({1, 2, 3});
    rig.preparer.autoCook = true;
    REQUIRE(CreateEngineAssetManager(rig.PreparerDesc(), rig.manager, nullptr));
    CHECK(rig.manager->Loader().EntryCount() == 0);
    CHECK(rig.Load(1) == ErrorCode::None);
    CHECK(rig.held.IsValid() && rig.held.Asset() == FixedId(1));
    CHECK(rig.preparer.begins == 1);
    CHECK(rig.preparer.pumps != 0);
    auto found = rig.manager->FindByPath(rig.scene.EntryOf(3).pathHint.View());
    REQUIRE(found);
    CHECK(found.Value() == FixedId(3));
    rig.held = AssetLease();
}

// Initialize 오류는 그대로 온다(프로필 다름 Unsupported·IncompatibleCook 진단). out은 그대로(앞서
// 둔 AssetManager가 남는다)이고 준비자는 놓지 않는다(handle을 만들지도 놓지도 않았다).
TEST(EngineAssets_CreateManagerInitializeFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateRig rig(env);
    REQUIRE(rig.Cook());
    REQUIRE(CreateEngineAssetManager(rig.Desc(), rig.manager, nullptr));
    AssetManager* before = rig.manager.Get();
    for (const bool withPreparer : {false, true}) {
        EngineAssetManagerDesc desc = withPreparer ? rig.PreparerDesc() : rig.Desc();
        desc.runtimeProfile = "Mac";
        AssetDiagnostic diagnostic;
        auto made = CreateEngineAssetManager(desc, rig.manager, &diagnostic);
        CHECK(!made && made.Error() == ErrorCode::Unsupported);
        CHECK(diagnostic.code == AssetDiagnosticCode::IncompatibleCook);
        CHECK(rig.manager.Get() == before);
    }

    CHECK(rig.preparer.begins == 0 && rig.preparer.releases == 0 && rig.preparer.live == 0);
}

// 할당 실패: 만들기·Initialize의 모든 할당 지점이 OutOfMemory이고 out은 그대로(빈 값)다. 지나면
// 기준 결과(로드)다.
TEST(EngineAssets_CreateManagerAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateRig rig(env);
    REQUIRE(rig.Cook());
    test::NFailAllocator failing(env.allocator);
    EngineAssetManagerDesc desc = rig.Desc();
    desc.allocator = &failing;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = CreateEngineAssetManager(desc, rig.manager, nullptr);
        failing.DisableFailure();
        if (made) {
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
        CHECK(rig.manager.Get() == nullptr);
        ++failures;
        REQUIRE(attempt < CreateAttemptLimit);
    }

    CHECK(failures > 1);
    CHECK(rig.Load(1) == ErrorCode::None);
    rig.held = AssetLease();
}

} // namespace rocks::test::engine_asset_manager_tests_file
