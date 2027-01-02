#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LevelMeshBatching/SourceMesh.h>

// 모은 메시를 같은 것끼리 나누는 일이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.3절 4–7).
namespace rocks::mesh_batch {

// 구운 묶음 컴포넌트(InstancedStaticMeshComponent)의 이름 앞부분이다.
inline constexpr StringView BatchNamePrefix = "MeshBatch_";

// 묶음 하나다. 결과 InstancedStaticMeshComponent 하나가 된다.
struct MeshBatch {
    explicit MeshBatch(Allocator& allocator) noexcept
        : name(allocator), record(allocator), transforms(allocator), customData(allocator),
          firstName(allocator) {
    }

    // prefab 노드 번호다. 기준이 같으면 인스턴스가 늘거나 줄어도 같다.
    Guid node;
    String name;
    Array<uint8> record;
    Array<Transform> transforms;
    Array<float> customData;
    int32 customFloats = 0;
    // 원본 순서로 첫 원본의 Actor와 컴포넌트 이름, 그리고 원본의 수다.
    Guid firstActor;
    String firstName;
    uint32 sources = 0;
};

struct MeshBatchSet {
    explicit MeshBatchSet(Allocator& allocator) noexcept : batches(allocator) {
    }

    Array<MeshBatch> batches;
    // 묶음 내용 전체에서 나온 값이다(LevelMeshBatchActor::batchKey).
    Guid key;
    uint32 instances = 0;
};

// meshes를 나눠 out을 채운다. 결과는 meshes의 순서와 상관없다. meshes의 값은 옮겨 가거나 순서가
// 바뀐다. 오류: 인스턴스가 int32를 넘음 CapacityExceeded(Error 로그), 할당 실패.
//
// 사용 예:
//   MeshBatchSet set(allocator);
//   if (auto grouped = GroupMeshes(allocator, collector.Meshes(), set); !grouped) { ... }
ROCKS_LEVELMESHBATCHING_API Result<void>
GroupMeshes(Allocator& allocator, Array<SourceMesh>& meshes, MeshBatchSet& out) noexcept;

} // namespace rocks::mesh_batch
