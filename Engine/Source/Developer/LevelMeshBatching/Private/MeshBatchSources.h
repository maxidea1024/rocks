#pragma once

#include "MeshBatchRecord.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <LevelMeshBatching/MeshBatchReport.h>
#include <Object/AssetId.h>
#include <PrefabEditor/EditorLevelWorld.h>

// 묶을 원본을 여는 일과 모으는 일이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.2절
// MB4–MB11).
namespace rocks::mesh_batch {

// 구운 묶음 컴포넌트(InstancedStaticMeshComponent)의 이름 앞부분이다.
inline constexpr StringView BatchNamePrefix = "MeshBatch_";

// 묶을 컴포넌트 하나다. 인스턴스 변환은 묶기 World 좌표(= 최상위 원본 레벨 좌표)다.
struct SourceMesh {
    explicit SourceMesh(Allocator& allocator) noexcept
        : name(allocator), record(allocator), transforms(allocator), customData(allocator) {
    }

    // 묶기 World 안 Actor의 Entity ID와 컴포넌트 이름이다(정렬 순서).
    Guid actor;
    String name;
    Array<uint8> record;
    bool standsAlone = false;
    Array<Transform> transforms;
    // 인스턴스마다 customFloats개씩 이은 값이다.
    Array<float> customData;
    int32 customFloats = 0;
};

// 레벨 하나와 그 안에 놓인 레벨을 되풀이로 열어 정적 메시를 모은다.
//
// 사용 예:
//   SourceCollector collector(allocator, world, report);
//   if (auto collected = collector.Collect(levelId, &failure); !collected) { return collected; }
//   for (SourceMesh& mesh : collector.Meshes()) { ... }
class SourceCollector {
public:
    // world(열린 빈 World)와 report는 이 객체보다 오래 산다.
    SourceCollector(Allocator& allocator, EditorLevelWorld& world,
                    MeshBatchReport& report) noexcept;
    SourceCollector(const SourceCollector&) = delete;
    SourceCollector& operator=(const SourceCollector&) = delete;

    // 오류: 레벨을 여는 오류, 온전히 열리지 않은 레벨과 원본을 잃은 묶음 DependencyFailed, 고리와
    // 놓을 수 없는 변환 InvalidArgument, 너무 깊음 CapacityExceeded, 할당 실패(모두 Error 로그).
    // containing은 결과가 놓일 레벨이다(null id면 없다). 원본에서 다시 만나면 고리다.
    Result<void> Collect(AssetId level, AssetId containing, AssetDiagnostic* failure) noexcept;

    Array<SourceMesh>& Meshes() noexcept {
        return meshes_;
    }

private:
    struct LevelTask {
        explicit LevelTask(Allocator& allocator) noexcept : ancestors(allocator) {
        }

        AssetId level;
        Transform transform{};
        Guid instance;
        // 이 레벨을 구운 묶음 Actor의 값이다. 묶음의 컴포넌트에 걸리던 것이라 원본의 메시에도 건다.
        OwnerValues batch;
        // 바깥부터 이 레벨을 담은 레벨들이다(고리 검사).
        Array<AssetId> ancestors;
    };

    Result<void> OpenLevel(const LevelTask& task, AssetDiagnostic* failure) noexcept;
    Result<void> CollectActor(ObjectHandle actor, const LevelTask& task) noexcept;
    // actor가 놓은 레벨이나 actor가 구운 묶음의 원본을 열 차례에 넣는다. 놓은 레벨이 비었거나
    // actor에 수명이 있으면(hasLifeSpan) 거짓이다.
    Result<bool> PushPlaced(ObjectHandle actor, bool isBatch, bool hasLifeSpan,
                            const OwnerValues& owner, const LevelTask& outer) noexcept;
    Result<void> ReportPlacedLevel(ObjectHandle actor) noexcept;
    Result<void> PushInner(ObjectHandle actor, AssetId level, const OwnerValues& batch,
                           const LevelTask& outer) noexcept;
    void LogCycle(const LevelTask& inner, AssetId level) noexcept;
    // level이 결과가 놓일 레벨이면 Error 로그 뒤 InvalidArgument다(MR6).
    Result<void> CheckContaining(AssetId level) noexcept;
    // 묶었으면 참이다. 묶지 못했으면 보고에 적고 거짓이다. 인스턴스가 없으면 적지 않고 거짓이다.
    Result<bool> CollectMesh(ObjectHandle component, ObjectHandle actor, const OwnerValues& owner,
                             bool ownerCanBatch) noexcept;
    Result<bool> Skip(ObjectHandle actor, const SourceMesh& mesh,
                      MeshBatchSkipReason reason) noexcept;
    // 사람이 알아볼 Actor의 이름이다: 표시 이름, 없으면 클래스 이름(Actor에는 객체 이름이 없다).
    Result<void> ReadActorName(ObjectHandle actor, String& out) noexcept;

    Allocator& allocator_;
    EditorLevelWorld& world_;
    MeshBatchReport& report_;
    ComponentRecorder recorder_;
    AssetId containing_;
    Array<LevelTask> tasks_;
    Array<SourceMesh> meshes_;
};

} // namespace rocks::mesh_batch
