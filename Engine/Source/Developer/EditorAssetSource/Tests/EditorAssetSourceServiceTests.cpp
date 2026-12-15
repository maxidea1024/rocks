#include "EditorAssetSourceTestSupport.h"

#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceService.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 에디터 원천 호스트 서비스 시험이다(Docs/Design/AssetSystem 22.4.1 AS5e2): 네 함수가 원천과 같은
// 값(머리·루트·client 만들기·파괴 — 기반 형식으로 부른다), 원천 오류 전달(다른 스레드), 목록
// 용량 할당 실패. 호스트 서비스 표로 찾는 것은 EngineAssets 원천 모드 시험이 본다. 계약 위반
// Fatal은 EditorAssetSourceDeathTests.cpp다.
namespace rocks::test::editor_asset_source_service_tests_file {

using namespace rocks::editor_source_test;

EditorAssetSourceStats ServiceSourceStats(const EditorAssetSource& source) noexcept {
    EditorAssetSourceStats stats;
    CHECK(source.Describe(stats));
    return stats;
}

// 네 함수는 원천 그대로다: Manifest는 원천 Header(같은 객체 — profileId는 호스트 id), CookedRoot는
// 원천 루트, CreatePreparer는 원천 client(준비자로 쓴다), DestroyPreparer는 그 client를 파괴한다
// (만든 순서와 관계없이).
TEST(EditorAssetSource_ServiceForwards) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-service");
    REQUIRE(scene.ready);
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    EditorAssetSourceService service(source);
    CHECK(&service.Manifest() == &source.Header());
    CHECK(service.Manifest().profileId.View() == "Windows");
    CHECK(service.Manifest().entries.IsEmpty());
    CHECK(service.CookedRoot().Data() == source.CookedRoot().Data());
    CHECK(service.CookedRoot() == source.CookedRoot());
    CHECK(service.CookedRoot().EndsWith("/Saved/EditorCooked/Windows",
                                        StringComparison::CaseSensitive));
    CHECK(service.LivePreparers() == 0);

    AssetPrepareService* found = &service;
    auto first = found->CreatePreparer();
    auto second = found->CreatePreparer();
    REQUIRE(first && second);
    CHECK(first.Value() != second.Value());
    CHECK(service.LivePreparers() == 2);
    CHECK(ServiceSourceStats(source).clients == 2);
    // 준비자는 원천 client다(원천 색인으로 경로를 찾는다).
    auto path = first.Value()->FindByPath("/Game/Leaf");
    REQUIRE(path);
    CHECK(path.Value() == FixedId(LeafId));

    // 나중에 만든 것부터 놓는다(목록 앞 칸을 건너뛰고 찾는다).
    found->DestroyPreparer(*second.Value());
    CHECK(service.LivePreparers() == 1);
    CHECK(ServiceSourceStats(source).clients == 1);
    found->DestroyPreparer(*first.Value());
    CHECK(service.LivePreparers() == 0);
    CHECK(ServiceSourceStats(source).clients == 0);
}

// 원천 오류는 그대로 온다(다른 스레드 WrongThread). 목록 칸은 이미 있어 다른 스레드는 할당하지
// 않는다. 목록·client 수는 그대로다.
TEST(EditorAssetSource_ServiceForwardsErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-service-errors");
    REQUIRE(scene.ready);
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    EditorAssetSourceService service(source);
    auto warm = service.CreatePreparer();
    REQUIRE(warm);
    service.DestroyPreparer(*warm.Value());

    struct OffThread {
        EditorAssetSourceService* service = nullptr;
        ErrorCode error = ErrorCode::None;
    };

    OffThread off;
    off.service = &service;
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<OffThread*>(context);
                    state.error = state.service->CreatePreparer().Error();
                },
                &off) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(off.error == ErrorCode::WrongThread);
    CHECK(service.LivePreparers() == 0);
    CHECK(ServiceSourceStats(source).clients == 0);
}

// 할당 실패: 목록 용량(첫 할당)이 실패하면 client를 만들지 않는다. client 만들기의 할당 실패도
// OutOfMemory이고 목록·client 수는 그대로다. 지나면 기준 결과다.
TEST(EditorAssetSource_ServiceAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-service-oom");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    EditorAssetSource source;
    REQUIRE(source.Initialize(config));
    EditorAssetSourceService service(source);

    uint32 failures = 0;
    AssetPackagePreparer* preparer = nullptr;
    for (uint64 attempt = 1; preparer == nullptr; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = service.CreatePreparer();
        const uint64 attempts = failing.Attempts();
        failing.DisableFailure();
        if (made) {
            preparer = made.Value();
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
        CHECK(service.LivePreparers() == 0);
        CHECK(ServiceSourceStats(source).clients == 0);
        // 첫 실패는 목록 용량이다 — client 만들기 전이라 할당은 그 하나뿐이다.
        if (attempt == 1) {
            CHECK(attempts == 1);
        }

        ++failures;
        REQUIRE(attempt < 1000);
    }

    CHECK(failures > 1);
    CHECK(service.LivePreparers() == 1);
    CHECK(ServiceSourceStats(source).clients == 1);
    service.DestroyPreparer(*preparer);
    CHECK(ServiceSourceStats(source).clients == 0);
}

} // namespace rocks::test::editor_asset_source_service_tests_file
