#pragma once

#include "../../EditorBackend/Tests/MeshBatchSourceTestSupport.h"
#include "../Private/MeshBatchJobs.h"
#include "../Private/MeshBatchSummary.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <PrefabEditor/PrefabAssetHooks.h>

// 레벨 메시 묶기 메뉴 시험들이 같이 쓰는 장면이다(Docs/Design/RocksStrata 58.6절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::mesh_batch_test {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::EditorAssetSession;
using editor::MeshBatchJobs;
using editor::MeshBatchProgress;
using editor::MeshBatchSummary;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;

inline constexpr StringView BatchPath = "/Game/Maps/Other_Batch";
inline constexpr StringView SecondBatchPath = "/Game/Maps/Other_Batch1";

// 원본은 Other 레벨이다. Main 레벨은 비어 있고, OpenMain이 편집 세션에 연다.
struct JobScene {
    explicit JobScene(AssetEnv& env) noexcept
        : env(env), scene(env), summary(env.allocator), before(env.allocator) {
        scene.extraTypes = &mesh_batch_source_test::RegisterBatchTypes;
        auto prefabs = RegisterPrefabAssetHooks(scene.base.hooks);
        if (!prefabs || !scene.Start(env)) {
            return;
        }

        prefabHooks = Move(prefabs.Value());
        ready = mesh_batch_source_test::AddMeshesToLevel(scene, env, OtherLevelId,
                                                         {mesh_batch_source_test::ChairMesh,
                                                          mesh_batch_source_test::TableMesh,
                                                          mesh_batch_source_test::ChairMesh}) &&
                Packages().CollectOpen(before).IsOk();
    }

    EditorAssetSession& Session() noexcept {
        return scene.base.session;
    }

    EditorPackageSet& Packages() noexcept {
        return Session().Packages();
    }

    // 일을 시작하기 전과 열린 패키지가 같은지다.
    bool HasSameOpenPackages() noexcept {
        Array<AssetId> now(env.allocator);
        bool same = Packages().CollectOpen(now) && now.Size() == before.Size();
        for (usize index = 0; same && index < now.Size(); ++index) {
            same = now[index] == before[index];
        }

        return same;
    }

    bool OpenMain() noexcept {
        before.Clear();
        return scene.levels->Open(FixedId(MainLevelId)).IsOk() &&
               Packages().CollectOpen(before).IsOk();
    }

    MeshBatchJobs Jobs(MeshBatchProgress* progress = nullptr) noexcept {
        summary = MeshBatchSummary(env.allocator);
        return MeshBatchJobs(env.allocator, {.assets = &Session(), .progress = progress});
    }

    AssetId Create(StringView path = BatchPath, uint64 level = OtherLevelId) noexcept {
        return Jobs().Create(FixedId(level), path, summary);
    }

    bool HasAsset(StringView path) noexcept {
        return scene.base.Entry(path) != nullptr;
    }

    bool IsSummary(uint32 updated, uint32 upToDate, uint32 failed) const noexcept {
        return summary.updated == updated && summary.upToDate == upToDate &&
               summary.failed == failed;
    }

    AssetEnv& env;
    LevelScene scene;
    AssetTypeHookRegistration prefabHooks;
    MeshBatchSummary summary;
    Array<AssetId> before;
    bool ready = false;
};

} // namespace rocks::mesh_batch_test

#endif
