// 묶기 화면 확인의 레벨을 만드는 도구이자 그 내용의 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.10절). 두 레벨의 그림은 Sandbox self-test가 견준다.
#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "MeshBatchYardContent.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatchingCommandlets/LevelMeshBatchCommandlet.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <TestSupport/Environment.h>
#include <TestSupport/Test.h>
#include <stdio.h>

namespace rocks::mesh_batch_yard_content_tests_file {

namespace {

using namespace rocks::commandlet_test;
using namespace rocks::mesh_batch_yard;

// 이 변수가 있으면 그 프로젝트에 저장한다.
constexpr const char* ContentProjectVariable = "ROCKS_MESH_BATCH_PROJECT";
// 임시 프로젝트에서 쓰는, 색인에 없는 에셋이다. 저장과 묶기는 값만 본다.
constexpr YardAssets AbsentAssets{AssetId{Guid{YardIdHigh, 0x20}}, AssetId{Guid{YardIdHigh, 0x21}},
                                  AssetId{Guid{YardIdHigh, 0x22}}, AssetId{Guid{YardIdHigh, 0x23}}};

struct YardScene {
    explicit YardScene(const char* tag) noexcept : project(tag), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeHooks.registerHooks = &RegisterProductTypeHooks;
        ready = project.ready;
    }

    // directory의 프로젝트를 열어 fn(EditSession&)을 부른다.
    template <class Fn>
    bool Open(StringView directory, bool write, Fn&& fn) noexcept {
        captured.error.Clear();
        EditSession session(context);
        auto failure = Result<int32>::Success(1);
        CommandletOutput output = captured.Output();
        const bool passed = OpenSession(output, allocator, "mesh-batch-yard", directory,
                                        StringView(), StringView(), write, session, failure) &&
                            fn(session);
        PrintProblems();
        return passed;
    }

    bool Batch(StringView directory) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        auto level = TryFormat(allocator, "--level={}", YardLevelPath);
        auto prefab = TryFormat(allocator, "--prefab={}", YardPrefabPath);
        auto target = TryFormat(allocator, "--project={}", directory);
        if (!level || !prefab || !target) {
            return false;
        }

        const StringView args[] = {level.Value().View(), prefab.Value().View(),
                                   target.Value().View()};
        CommandletOutput output = captured.Output();
        auto code = RunLevelMeshBatchCommand(&context, args, output);
        PrintProblems();
        return code && code.Value() == 0;
    }

    void PrintProblems() const noexcept {
        printf("%.*s", static_cast<int>(captured.error.ByteCount()), captured.error.Data());
    }

    SystemAllocator allocator;
    CommandScene project;
    AssetCommandContext context;
    Captured captured;
    bool ready = false;
};

// Sandbox TestContent의 Cornell box 에셋을 찾는다. 하나라도 없으면 거짓이다.
bool FindCornellAssets(Allocator& allocator, EditSession& session, YardAssets& out) noexcept {
    struct Wanted {
        StringView path;
        AssetId* id;
    };

    const Wanted wanted[] = {{"/Game/CornellBox/SM_CornellCube", &out.cube},
                             {"/Game/CornellBox/M_White", &out.white},
                             {"/Game/CornellBox/M_Red", &out.red},
                             {"/Game/CornellBox/M_Green", &out.green}};
    for (const Wanted& asset : wanted) {
        auto logical = ParseLogicalPath(allocator, asset.path);
        if (!logical) {
            return false;
        }

        auto found = session.service->Index().FindByPath(logical.Value());
        if (!found) {
            printf("  %.*s is not in the project\n", static_cast<int>(asset.path.ByteCount()),
                   asset.path.Data());
            return false;
        }

        *asset.id = found.Value()->id;
    }

    return true;
}

// 이 시험이 만들 에셋이 이미 있으면 까닭을 적고 거짓을 돌려준다. 남의 프로젝트에서 스스로 지우지는
// 않는다.
bool HasNoYardAssets(Allocator& allocator, EditSession& session) noexcept {
    const StringView paths[] = {YardLevelPath, YardPrefabPath, YardBatchedLevelPath};
    bool isClean = true;
    for (const StringView path : paths) {
        auto logical = ParseLogicalPath(allocator, path);
        if (!logical) {
            return false;
        }

        if (session.service->Index().FindByPath(logical.Value())) {
            printf("  %.*s already exists; delete it before running this test\n",
                   static_cast<int>(path.ByteCount()), path.Data());
            isClean = false;
        }
    }

    return isClean;
}

} // namespace

// ROCKS_MESH_BATCH_PROJECT가 있으면 그 프로젝트에 쓴다. 두 레벨과 prefab이 이미 있으면 실패하므로
// 사람이 먼저 지운다. 예:
//   ROCKS_MESH_BATCH_PROJECT=Programs/Sandbox/TestContent EngineTests --filter
//   MeshBatchYardContent_
TEST(MeshBatchYardContent_SavesLevels) {
    YardScene scene("mesh-batch-yard");
    REQUIRE(scene.ready);
    StringBuilder<512> given(scene.allocator);
    (void)test::ReadEnvironmentVariable(ContentProjectVariable, given);
    const bool isGiven = !given.View().IsEmpty();
    const StringView directory = isGiven ? given.View() : scene.project.root.Root();
    YardAssets assets = AbsentAssets;
    REQUIRE(scene.Open(directory, true, [&](EditSession& session) noexcept {
        return HasNoYardAssets(scene.allocator, session) &&
               (!isGiven || FindCornellAssets(scene.allocator, session, assets)) &&
               MeshBatchYardContent(scene.allocator, session, assets).SaveOriginal();
    }));

    REQUIRE(scene.Batch(directory));
    auto summary = TryFormat(scene.allocator,
                             "{}: {} instances in {} batches from {} components, 0 left out\n",
                             YardPrefabPath, YardInstances, YardBatches, YardComponents);
    REQUIRE(summary);
    CHECK(StringView(scene.captured.out.View()) == summary.Value().View());

    REQUIRE(scene.Open(directory, true, [&](EditSession& session) noexcept {
        return MeshBatchYardContent(scene.allocator, session, assets).SaveBatched().IsOk();
    }));

    // 묶은 레벨에는 광원, PlayerStart, WorldSettings와 묶음 Actor 하나뿐이다.
    CHECK(scene.Open(directory, false, [&](EditSession& session) noexcept {
        EditorLevelWorldDesc desc;
        desc.packages = &session.service->Packages();
        desc.types = &session.types.Types();
        desc.names = &session.types.Names();
        desc.name = "MeshBatchYardReading";
        desc.context = YardWorldContext;
        EditorLevelWorld world(scene.allocator);
        if (!world.Open(desc)) {
            return false;
        }

        auto level = world.OpenLevel(YardBatchedLevelId, true, nullptr);
        if (!level) {
            return false;
        }

        int32 batches = 0;
        int32 others = 0;
        world.Get().ForEachActor([&](ObjectHandle actor) noexcept {
            // World의 persistent Level에도 WorldSettings가 하나 있다.
            auto owner = world.Get().GetActorLevel(actor);
            if (!owner || owner.Value() != level.Value().level) {
                return;
            }

            auto source = world.Get().With<LevelMeshBatchActor>(
                actor, [](LevelMeshBatchActor& value) noexcept { return value.sourceLevel.asset; });
            batches += source && source.Value() == YardLevelId ? 1 : 0;
            others += source ? 0 : 1;
        });
        CHECK(batches == 1);
        CHECK(others == 3);
        return true;
    }));
}

} // namespace rocks::mesh_batch_yard_content_tests_file
