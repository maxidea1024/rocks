#pragma once

#include "ObjectRegistryInternal.h"

#include <Object/ObjectRegistry.h>

namespace rocks::detail {

// Registry가 잠금 안에서 슬롯을 본 누적 횟수다. 성능 회귀를 시간 대신 걸음 수로 확인한다(한 번의
// 생성·회수가 보는 슬롯 수가 저장소 크기와 무관한지).
struct RegistryWorkCounters {
    uint64 freeSlotProbes = 0; // 생성이 빈 슬롯을 고르며 본 슬롯 수(빈 목록 생성마다 1, 되살리기 0)
    uint64 reclaimProbes = 0;  // 회수 대상 목록에서 본 슬롯 수(회수한 것과 지연으로 분류한 것)
};

// ObjectRegistry 내부에 닿는 통로다(friend). 계수와 저장소 시작은 시험만 읽는다. Batch 함수는
// undo의 struct 기록(UndoStructElements.cpp)이 묶음 게시 구간 안에서 쓴다.
struct ObjectRegistryAccess {
    static RegistryWorkCounters WorkCounters(const ObjectRegistry& registry) noexcept {
        platform::LockGuard lock(registry.gate_);
        return {registry.freeSlotProbes_, registry.reclaimProbes_};
    }

    // 소유자 범위 검사가 hot의 object와 타입 기반 위치(TypeLease::ObjectOffset)로 유도하는 저장소
    // 시작이다. handle은 생성된 객체여야 한다.
    static uptr DerivedStorageStart(const ObjectRegistry& registry, ObjectHandle handle) noexcept {
        platform::LockGuard lock(registry.gate_);
        return ObjectRegistry::StorageStartOf(*registry.FindSlot(handle));
    }

    // 생성이 cold에 기록한 실제 저장소 시작이다.
    static uptr RecordedStorageStart(const ObjectRegistry& registry, ObjectHandle handle) noexcept {
        platform::LockGuard lock(registry.gate_);
        return reinterpret_cast<uptr>(registry.ColdOf(*registry.FindSlot(handle)).storage);
    }

    // 구간 owner의 컨테이너에서 빠지는 간선 하나를 적는다.
    static void NoteBatchRemoved(ObjectRegistry& registry, ObjectHandle removed) noexcept {
        registry.NoteBatchRemoved(removed);
    }

    // 구간 owner의 컨테이너에 들어가는 간선 하나를 게시한다. retained는 옛 내용이 쥐고 있던
    // 대상인지다(그런 대상은 죽어 있어도 받는다).
    static void PublishBatchTarget(ObjectRegistry& registry, ObjectHandle& value,
                                   bool (*retained)(const void*, ObjectHandle) noexcept,
                                   const void* state) noexcept {
        registry.PublishBatchTarget(value, nullptr, retained, state);
    }

    // live의 원소 버퍼를 recorded와 맞바꾼다(기대 타입은 준비가 이미 보았다).
    static void SwapBatchArray(ObjectRegistry& registry, ObjectRefArrayStorage& live,
                               ObjectRefArrayStorage& recorded) noexcept {
        registry.PublishBatchArray(live, recorded, nullptr);
    }
};

} // namespace rocks::detail
