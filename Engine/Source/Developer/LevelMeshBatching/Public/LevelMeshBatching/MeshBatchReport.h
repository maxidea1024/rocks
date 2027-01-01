#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks {

// 정적 메시 컴포넌트를 묶지 못한 이유다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.2절
// MB8·MB10).
enum class MeshBatchSkipReason : uint8 {
    // StaticMeshComponent나 InstancedStaticMeshComponent의 파생 클래스다.
    DerivedClass,
    // 메시가 비었다.
    NoMesh,
    // 월드 변환에 shear가 있어 인스턴스 변환으로 나타낼 수 없다.
    Sheared,
    // 물리 시뮬레이션이 켜져 있다(인스턴스 body는 시뮬레이션하지 않는다).
    SimulatesPhysics,
    // 다른 객체를 가리키는 값이나 이벤트 바인딩이 있다.
    ObjectReference,
    // 변환이 유한하지 않거나 scale 축이 0이다.
    InvalidTransform,
    // 인스턴스 custom data에 유한하지 않은 값이 있다.
    InvalidCustomData,
    // 소유 Actor가 꺼져 있거나, 수명이 있거나, World와 함께 저장된다. 놓은 레벨은 수명만 본다(다른
    // 값은 레벨을 읽는 일을 막지 않는다).
    OwnerState
};

// 묶으면서 Actor가 잃는 것이다(MB11 — 비트를 합친다).
enum class MeshBatchActorLoss : uint8 {
    None = 0,
    // 클래스가 하던 일이다(Actor·StaticMeshActor·LevelMeshBatchActor가 아닌 클래스).
    ClassBehavior = 1,
    Tags = 2,
    // World layer, runtime grid, 공간 로드 값이다.
    Streaming = 4,
    // HLOD에 넣을지와 HLOD 층이다.
    Hlod = 8
};

constexpr MeshBatchActorLoss operator|(MeshBatchActorLoss left, MeshBatchActorLoss right) noexcept {
    return static_cast<MeshBatchActorLoss>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr bool HasLoss(MeshBatchActorLoss value, MeshBatchActorLoss loss) noexcept {
    return (static_cast<uint8>(value) & static_cast<uint8>(loss)) != 0;
}

// 묶지 못한 컴포넌트 하나다.
struct SkippedMeshComponent {
    // 묶기 World 안 Actor의 Entity ID다. 최상위 레벨의 Actor도 원본 레벨의 인스턴스로 열리므로
    // 레벨에 저장된 값과 다르다. 이름으로 찾는다.
    Guid actor;
    // "<Actor 표시 이름이나 클래스>.<컴포넌트 이름>"이다. 놓은 레벨을 통째로 뺐으면 Actor 이름만
    // 있다.
    String name;
    MeshBatchSkipReason reason = MeshBatchSkipReason::NoMesh;
};

// 메시는 묶었지만 다른 것을 잃는 Actor 하나다.
struct ReducedMeshActor {
    Guid actor;
    String name;
    MeshBatchActorLoss losses = MeshBatchActorLoss::None;
};

// 묶기 결과의 보고다. 묶지 못한 것이 있어도 저장은 성공한다(목록은 Warning 로그로도 남는다).
//
// 사용 예:
//   MeshBatchReport report(allocator);
//   if (auto saved = SaveLevelMeshBatch(allocator, set, lock, input, report, &failure); saved) {
//       ShowSkipped(report.skipped.View());
//   }
struct MeshBatchReport {
    explicit MeshBatchReport(Allocator& allocator) noexcept
        : skipped(allocator), reduced(allocator) {
    }

    // 본 정적 메시 컴포넌트 수다(묶지 못한 것 포함, 편집기 전용은 빼고).
    uint32 sourceComponents = 0;
    uint32 batches = 0;
    uint32 instances = 0;
    Array<SkippedMeshComponent> skipped;
    Array<ReducedMeshActor> reduced;
    // 저장된 묶음이 이미 원본과 같아 쓰지 않았다.
    bool isUpToDate = false;
    // 묶을 수 있는 메시가 하나도 없어 실패했다. 다른 실패와 구별해 알릴 때 쓴다.
    bool hasNothingToBatch = false;
};

} // namespace rocks
