#include "ObjectRegistryGcInternal.h"

#include <Core/Algorithms.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

// ObjectRegistry의 강한 참조자 찾기다(FindStrongReferrers — Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.11절 ST4c3c). GC 표식과 같은 강한 간선 방문으로 살아 있는 객체마다
// 대상 집합에 닿는 간선 수를 센다. 살아 있는 객체 나열(CollectObjects — ScriptRuntime 30장 32.36절
// c2c-D2)도 같은 순회다.
namespace rocks {

namespace {

// 객체 하나의 간선 방문 상태다(정렬·중복 제거한 대상 집합과 이번 객체의 적중 수).
struct ReferrerScan {
    Span<const ObjectHandle> targets;
    uint32 hits = 0;
};

void CountReferrerEdge(void* pointer, ObjectHandle handle) noexcept {
    auto& scan = *static_cast<ReferrerScan*>(pointer);
    if (handle.IsNull()) {
        return;
    }

    if (algo::BinarySearch(scan.targets, handle, &ObjectHandleLess) != algo::NotFound) {
        ++scan.hits;
    }
}

} // namespace

Result<void> ObjectRegistry::FindStrongReferrers(const ObjectAccessContext& access,
                                                 Span<const ObjectHandle> targets,
                                                 Array<StrongReferrer>& out) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return valid;
    }

    for (const ObjectHandle target : targets) {
        if (target.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 대상 집합은 정렬·중복 제거한 사본이다(간선마다 이진 검색).
    Array<ObjectHandle> sorted(allocator_);
    if (auto reserved = sorted.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle target : targets) {
        if (!sorted.TryPushBack(target)) {
            platform::Fatal("Reserved referrer targets unexpectedly failed");
        }
    }

    algo::Sort(Span<ObjectHandle>(sorted.Data(), sorted.Size()), &ObjectHandleLess);
    usize unique = 0;
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (unique == 0 || !(sorted[unique - 1] == sorted[index])) {
            sorted[unique++] = sorted[index];
        }
    }

    if (auto shrunk = sorted.TryResize(unique); !shrunk) {
        return shrunk;
    }

    uint64 slots = 0;
    {
        platform::LockGuard lock(gate_);
        if (auto open = registry_detail::OpenState(closed_, processing_); !open) {
            return open;
        }

        // 진행 중인 생성 트랜잭션의 staged 객체는 순회에서 빠진다 — 그 참조를 못 본 채 끊고 지우면
        // Commit이 지운 대상을 가리키는 참조를 게시한다(Collect와 같은 Busy).
        if (constructions_ != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        // 처리 표시 아래에서는 생성·파괴·참조 변경이 Busy라 슬롯 상태와 객체 간선이 바뀌지 않는다.
        processing_ = true;
        slots = uint64(chunkCount_) * registry_detail::SlotsPerChunk;
    }

    const usize before = out.Size();
    ReferrerScan scan{sorted.View()};
    TraceVisitor visitor(&scan, &CountReferrerEdge);
    for (uint64 index = 0; index < slots; ++index) {
        const Slot* slot = SlotAt(static_cast<uint32>(index));
        if (slot->state != registry_detail::SlotState::Alive || IsCutoff(slot)) {
            continue;
        }

        const GcHot& hot = HotOf(slot->index);
        scan.hits = 0;
        VisitStrongEdges(gcTypes_[hot.type], *hot.object, visitor);
        if (scan.hits == 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(StrongReferrer{HandleOf(*slot), scan.hits}); !pushed) {
            (void)out.TryResize(before);
            return EndProcessing(Result<void>::Failure(pushed.Error()));
        }
    }

    return EndProcessing(Result<void>::Success());
}

Result<void> ObjectRegistry::CollectObjects(const ObjectAccessContext& access,
                                            Array<ObjectHandle>& out) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return valid;
    }

    uint64 slots = 0;
    {
        platform::LockGuard lock(gate_);
        if (auto open = registry_detail::OpenState(closed_, processing_); !open) {
            return open;
        }

        // 진행 중인 생성 트랜잭션의 staged 객체는 순회에서 빠진다(FindStrongReferrers와 같은 Busy).
        if (constructions_ != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        processing_ = true;
        slots = uint64(chunkCount_) * registry_detail::SlotsPerChunk;
    }

    const usize before = out.Size();
    for (uint64 index = 0; index < slots; ++index) {
        const Slot* slot = SlotAt(static_cast<uint32>(index));
        if (slot->state != registry_detail::SlotState::Alive || IsCutoff(slot)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(HandleOf(*slot)); !pushed) {
            (void)out.TryResize(before);
            return EndProcessing(Result<void>::Failure(pushed.Error()));
        }
    }

    return EndProcessing(Result<void>::Success());
}

} // namespace rocks
