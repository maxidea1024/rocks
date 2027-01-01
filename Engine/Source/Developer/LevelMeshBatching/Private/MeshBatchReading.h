#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <LevelMeshBatching/MeshBatchGroups.h>
#include <LevelMeshBatching/MeshBatchReport.h>
#include <PrefabEditor/EditorLevelWorld.h>

// 원본 레벨을 임시 World에 열어 나눈 내용으로 만드는 일이다. prefab 저장과 제자리 다시 묶기가 같이
// 쓴다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.3절·16.43.9절).
namespace rocks::mesh_batch {

// 임시 World를 여는 데 쓰는 값이다. 포인터는 World보다 오래 산다.
struct BatchingWorldInput {
    EditorPackageSet* packages = nullptr;
    TypeRegistry* types = nullptr;
    NamePool* names = nullptr;
    config::ConfigContext* settings = nullptr;
    ContextId context;
};

// 오류: World를 만드는 오류(Error 로그).
Result<void> OpenBatchingWorld(const BatchingWorldInput& input, EditorLevelWorld& out) noexcept;

// source의 메시를 모아 나눈다. containing은 묶음이 놓일 레벨이다(없으면 null id — prefab에 저장할
// 때). report의 수를 채우고, 묶을 것이 없어도 성공이다. 오류: SourceCollector::Collect와
// GroupMeshes의 오류.
Result<void> ReadBatches(Allocator& allocator, EditorLevelWorld& world, AssetId source,
                         AssetId containing, MeshBatchSet& out, MeshBatchReport& report,
                         AssetDiagnostic* failure) noexcept;

void ClearReport(MeshBatchReport& report) noexcept;

} // namespace rocks::mesh_batch
