#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelMeshBatching/ComponentRecordOptions.h>
#include <LevelMeshBatching/MeshBatchReport.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <World/World.h>

// 컴포넌트의 묶기 기준이 되는 record다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.3절 1–3).
namespace rocks::mesh_batch {

// 소유 Actor에서 컴포넌트로 옮겨 적는 값이다.
struct OwnerValues {
    bool hidden = false;
    bool disablesCollision = false;
};

// 컴포넌트 하나의 결과다. record가 비면 묶지 않고 이유는 reason이다.
struct ComponentRecord {
    explicit ComponentRecord(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    bool skipped = false;
    MeshBatchSkipReason reason = MeshBatchSkipReason::ObjectReference;
    // 컴포넌트 거리가 있는 인스턴스 입력이다. 다른 컴포넌트와 합치지 않는다.
    bool standsAlone = false;
};

// StaticMeshComponent와 InstancedStaticMeshComponent를 InstancedStaticMeshComponent 형(또는
// ComponentRecordOptions::target)의 record 하나로 바꾼다. 값이 같으면 byte가 같다. 자리, 이름,
// 인스턴스 값은 담지 않는다.
//
// 사용 예:
//   ComponentRecorder recorder(allocator);
//   if (auto ready = recorder.Open(world); !ready) { return ready; }
//   ComponentRecord record(allocator);
//   auto encoded = recorder.Encode(component, owner, record);
class ROCKS_LEVELMESHBATCHING_API ComponentRecorder {
public:
    explicit ComponentRecorder(Allocator& allocator) noexcept;
    ComponentRecorder(const ComponentRecorder&) = delete;
    ComponentRecorder& operator=(const ComponentRecorder&) = delete;

    // world의 타입 표에서 두 클래스와 기본값 record를 잡는다. world는 이 객체보다 오래 산다. 오류:
    // options.resetFields에 없는 필드의 이름이 있음 NotFound(Error 로그), 타입 조회 오류, 할당
    // 실패.
    Result<void> Open(World& world, const ComponentRecordOptions& options = {}) noexcept;
    // component는 두 형 가운데 하나여야 한다(acceptsDerived면 그 파생도, target을 주었으면 target과
    // 그 파생만). 아니면 TypeMismatch다.
    Result<void> Encode(ObjectHandle component, const OwnerValues& owner,
                        ComponentRecord& out) noexcept;

private:
    struct Correction;

    Allocator& allocator_;
    World* world_ = nullptr;
    // record의 클래스다.
    TypeLease target_;
    // target_ 클래스 기본값의 record다(target_이 지킨다).
    Span<const uint8> defaults_{};
    Array<Guid> skipFields_;
    // 기본값을 적을 필드다.
    Array<Guid> resetFields_;
    bool dropsReferences_ = false;
    bool acceptsDerived_ = false;
    // target_이 인스턴스 컴포넌트인지다.
    bool writesInstances_ = true;

    bool Accepts(const TypeLease& source) const noexcept;
};

// record에 담지 않는 최상위 필드의 이름이다(시험이 같은 목록을 쓴다).
ROCKS_LEVELMESHBATCHING_API Span<const StringView> SkippedFieldNames() noexcept;

} // namespace rocks::mesh_batch
