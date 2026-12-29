#include <Renderer/RayGeometryCache.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainRayGrid.h>

namespace rocks::render {

namespace {

// 목록에서 칸 하나를 뺀다. 있었으면 참이다.
bool RemoveListedSlot(Array<uint32>& list, uint32 slot) noexcept {
    for (usize index = list.Size(); index-- > 0;) {
        if (list[index] == slot) {
            (void)list.TryRemoveAt(index);
            return true;
        }
    }

    return false;
}

} // namespace

RayGeometryCache::RayGeometryCache(Allocator& allocator) noexcept
    : slots_(allocator), freeSlots_(allocator), slotOfMesh_(allocator), pending_(allocator),
      updates_(allocator), triangles_(allocator, MaxRayTriangles), listedRequest_(allocator) {
}

void RayGeometryCache::BeginRequests(uint64 frame) noexcept {
    pending_.Clear();
    updates_.Clear();
    ++request_;
    if (frame_ == frame) {
        return;
    }

    frame_ = frame;
    builtCount_ = 0;
    builtTriangles_ = 0;
    updatedCount_ = 0;
    updatedTriangles_ = 0;
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        const RayGeometry& geometry = slots_[slot];
        if (geometry.state != RayGeometryState::Free &&
            frame > geometry.requestedFrame + RayGeometryKeepFrames) {
            Release(slot);
        }
    }
}

Result<uint32> RayGeometryCache::Request(RenderMeshId id, const RenderMesh& mesh,
                                         uint64 frame) noexcept {
    const uint32 meshIndex = id.slot.index;
    uint32 slot = meshIndex < slotOfMesh_.Size() ? slotOfMesh_[meshIndex] : NoRayGeometry;
    if (slot != NoRayGeometry && slots_[slot].mesh != id) {
        // 지운 메시의 번호를 다시 쓴 메시다.
        Release(slot);
        slot = NoRayGeometry;
    }

    if (auto reserved = ReserveLists(); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (slot == NoRayGeometry) {
        while (slotOfMesh_.Size() <= meshIndex) {
            if (auto pushed = slotOfMesh_.TryPushBack(NoRayGeometry); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }

        auto acquired = AcquireMesh(id, mesh);
        if (!acquired || acquired.Value() == NoRayGeometry) {
            return acquired;
        }

        slot = acquired.Value();
        slotOfMesh_[meshIndex] = slot;
    }

    slots_[slot].requestedFrame = frame;
    List(slot);
    return Result<uint32>::Success(slot);
}

Result<uint32> RayGeometryCache::RequestDeformed(RayDeformedGeometryRef& ref, RenderMeshId id,
                                                 const RenderMesh& mesh, uint32 row, uint32 gpuRow,
                                                 uint64 frame,
                                                 const RayDeformShape& shape) noexcept {
    // 옛 칸이 이미 놓인 뒤에 실패하면 다음 요청은 urgent가 아니다. 상한 안에서 빌드된다.
    bool replacesBuilt = false;
    if (Holds(ref) && slots_[ref.slot].mesh != id) {
        replacesBuilt = slots_[ref.slot].state == RayGeometryState::Built;
        Release(ref.slot);
    }

    if (auto reserved = ReserveLists(); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (!Holds(ref)) {
        ref = RayDeformedGeometryRef{};
        auto acquired = AcquireMesh(id, mesh);
        if (!acquired || acquired.Value() == NoRayGeometry) {
            return acquired;
        }

        ref = RayDeformedGeometryRef{acquired.Value(), slots_[acquired.Value()].serial};
        slots_[ref.slot].deformed = true;
        slots_[ref.slot].urgent = replacesBuilt;
    }

    slots_[ref.slot].shape = shape.stamp;
    slots_[ref.slot].worldOffset = shape.worldOffset;
    slots_[ref.slot].mirrored = shape.mirrored;
    RequestDeformedSlot(ref.slot, row, gpuRow, frame);
    return Result<uint32>::Success(ref.slot);
}

Result<uint32> RayGeometryCache::RequestTerrain(RayDeformedGeometryRef& ref,
                                                const RayTerrainGeometry& terrain, uint32 row,
                                                uint32 gpuRow, uint64 shape,
                                                uint64 frame) noexcept {
    if (Holds(ref) && (slots_[ref.slot].terrain.sideVertices != terrain.sideVertices ||
                       slots_[ref.slot].terrain.subsections != terrain.subsections)) {
        Release(ref.slot);
    }

    if (auto reserved = ReserveLists(); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (!Holds(ref)) {
        ref = RayDeformedGeometryRef{};
        auto acquired =
            Acquire(TerrainRayGridTriangles(terrain.sideVertices, terrain.subsections), 1);
        if (!acquired || acquired.Value() == NoRayGeometry) {
            return acquired;
        }

        ref = RayDeformedGeometryRef{acquired.Value(), slots_[acquired.Value()].serial};
        slots_[ref.slot].deformed = true;
    }

    slots_[ref.slot].terrain = terrain;
    slots_[ref.slot].shape = shape;
    RequestDeformedSlot(ref.slot, row, gpuRow, frame);
    return Result<uint32>::Success(ref.slot);
}

bool RayGeometryCache::Holds(const RayDeformedGeometryRef& ref) const noexcept {
    return ref.slot < slots_.Size() && ref.serial != 0 && slots_[ref.slot].serial == ref.serial &&
           slots_[ref.slot].deformed;
}

void RayGeometryCache::RequestDeformedSlot(uint32 slot, uint32 row, uint32 gpuRow,
                                           uint64 frame) noexcept {
    RayGeometry& geometry = slots_[slot];
    geometry.requestedFrame = frame;
    geometry.row = row;
    geometry.gpuRow = gpuRow;
    List(slot);
}

Result<uint32> RayGeometryCache::AcquireMesh(RenderMeshId id, const RenderMesh& mesh) noexcept {
    uint64 triangleCount = 0;
    uint32 sectionCount = 0;
    for (const RenderMeshSection& section : mesh.sections) {
        triangleCount += section.indexCount / 3;
        sectionCount += section.indexCount != 0 ? 1u : 0u;
    }

    auto acquired = Acquire(triangleCount, sectionCount);
    if (acquired && acquired.Value() != NoRayGeometry) {
        slots_[acquired.Value()].mesh = id;
    }

    return acquired;
}

// 새 칸을 잡는다. 삼각형 테이블이 가득 찼으면 NoRayGeometry다.
Result<uint32> RayGeometryCache::Acquire(uint64 triangleCount, uint32 sectionCount) noexcept {
    // 놓을 때 할당하지 않도록 칸을 늘리면서 빈 칸 목록의 자리도 잡는다.
    if (freeSlots_.IsEmpty()) {
        const uint32 added = SlotCount();
        if (auto reserved = freeSlots_.TryEnsureCapacity(usize{added} + 1); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (auto reserved = listedRequest_.TryEnsureCapacity(usize{added} + 1); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (auto pushed = slots_.TryPushBack(RayGeometry{}); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        (void)listedRequest_.TryPushBack(uint64{0});
        (void)freeSlots_.TryPushBack(added);
    }

    RayGeometry geometry;
    geometry.sectionCount = sectionCount;
    if (triangleCount == 0 || triangleCount > graphics::MaxRayTriangleCount) {
        geometry.state = RayGeometryState::Unusable;
    } else {
        auto first = triangles_.Allocate(static_cast<uint32>(triangleCount));
        if (!first) {
            if (first.Error() != ErrorCode::CapacityExceeded) {
                return Result<uint32>::Failure(first.Error());
            }

            if (!fullReported_) {
                fullReported_ = true;
                Log::Error(LogRenderer,
                           "The ray scene holds at most {Limit} triangles; meshes beyond that are "
                           "not traced (reported once)",
                           MaxRayTriangles);
            }

            return Result<uint32>::Success(NoRayGeometry);
        }

        geometry.firstTriangle = first.Value();
        geometry.triangleCount = static_cast<uint32>(triangleCount);
        geometry.state = RayGeometryState::Pending;
    }

    geometry.serial = nextSerial_++;
    const uint32 slot = freeSlots_.Last();
    (void)freeSlots_.TryResize(freeSlots_.Size() - 1);
    slots_[slot] = geometry;
    listedRequest_[slot] = 0;
    return Result<uint32>::Success(slot);
}

// 칸 하나를 더 넣을 자리를 잡는다. 갱신 목록의 칸은 모두 빌드 목록으로 옮겨 갈 수 있다(MarkLost).
Result<void> RayGeometryCache::ReserveLists() noexcept {
    const usize listed = pending_.Size() + updates_.Size() + 1;
    if (auto reserved = pending_.TryEnsureCapacity(listed); !reserved) {
        return reserved;
    }

    return updates_.TryEnsureCapacity(updates_.Size() + 1);
}

// 이번 적용의 목록에 한 번 넣는다. 자리는 ReserveLists가 잡았다.
void RayGeometryCache::List(uint32 slot) noexcept {
    const RayGeometry& geometry = slots_[slot];
    if (listedRequest_[slot] == request_) {
        return;
    }

    if (geometry.state == RayGeometryState::Pending) {
        (void)pending_.TryPushBack(slot);
        // 앞의 urgent 칸들 바로 뒤로 옮긴다. 나머지의 차례는 그대로다.
        for (usize index = pending_.Size() - 1;
             geometry.urgent && index > 0 && !slots_[pending_[index - 1]].urgent; --index) {
            pending_[index] = pending_[index - 1];
            pending_[index - 1] = slot;
        }
    } else if (geometry.state == RayGeometryState::Built && !IsCurrent(slot)) {
        (void)updates_.TryPushBack(slot);
    } else {
        return;
    }

    listedRequest_[slot] = request_;
}

bool RayGeometryCache::CanBuild(uint32 slot, uint32 plannedCount,
                                uint32 plannedTriangles) const noexcept {
    return slots_[slot].urgent || builtCount_ + plannedCount == 0 ||
           uint64{builtTriangles_} + plannedTriangles + slots_[slot].triangleCount <=
               uint64{budget_};
}

void RayGeometryCache::MarkBuilt(uint32 slot) noexcept {
    ROCKS_ASSERT(slots_[slot].state == RayGeometryState::Pending);
    slots_[slot].state = RayGeometryState::Built;
    slots_[slot].urgent = false;
    slots_[slot].updatedFrame = frame_;
    slots_[slot].builtShape = slots_[slot].shape;
    ++builtCount_;
    builtTriangles_ += slots_[slot].triangleCount;
}

void RayGeometryCache::MarkUpdated(uint32 slot) noexcept {
    ROCKS_ASSERT(slots_[slot].state == RayGeometryState::Built && slots_[slot].deformed);
    slots_[slot].updatedFrame = frame_;
    slots_[slot].builtShape = slots_[slot].shape;
    ++updatedCount_;
    updatedTriangles_ += slots_[slot].triangleCount;
}

bool RayGeometryCache::IsCurrent(uint32 slot) const noexcept {
    const RayGeometry& geometry = slots_[slot];
    const bool sameShape = geometry.shape != 0 && geometry.builtShape == geometry.shape;
    return geometry.state == RayGeometryState::Built &&
           (!geometry.deformed || geometry.updatedFrame == frame_ || sameShape);
}

void RayGeometryCache::MarkUnusable(uint32 slot) noexcept {
    slots_[slot].state = RayGeometryState::Unusable;
}

void RayGeometryCache::MarkLost(uint32 slot) noexcept {
    RayGeometry& geometry = slots_[slot];
    if (geometry.state != RayGeometryState::Built) {
        return;
    }

    geometry.state = RayGeometryState::Pending;
    geometry.updatedFrame = NoRayUpdateFrame;
    geometry.builtShape = 0;
    if (listedRequest_[slot] == request_) {
        // 이번 적용이 갱신하려던 칸은 바로 다시 빌드한다. 이미 빌드한 칸은 다음 프레임이다.
        if (RemoveListedSlot(updates_, slot)) {
            (void)pending_.TryPushBack(slot);
        }

        return;
    }

    // 움직이는 표면의 행은 요청한 적용에서만 뜻이 있으므로 다음 요청을 기다린다.
    if (!geometry.deformed && geometry.requestedFrame == frame_ && pending_.TryPushBack(slot)) {
        listedRequest_[slot] = request_;
    }
}

void RayGeometryCache::ResetBuilds() noexcept {
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        MarkLost(slot);
    }
}

void RayGeometryCache::RemoveMesh(RenderMeshId id) noexcept {
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        if (slots_[slot].state != RayGeometryState::Free && slots_[slot].mesh == id) {
            Release(slot);
        }
    }
}

void RayGeometryCache::Clear() noexcept {
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        if (slots_[slot].state != RayGeometryState::Free) {
            Release(slot);
        }
    }

    pending_.Clear();
    updates_.Clear();
}

void RayGeometryCache::Release(uint32 slot) noexcept {
    RayGeometry& geometry = slots_[slot];
    if (!geometry.deformed) {
        slotOfMesh_[geometry.mesh.slot.index] = NoRayGeometry;
    }

    if (geometry.triangleCount != 0) {
        triangles_.Free(geometry.firstTriangle, geometry.triangleCount);
    }

    geometry = RayGeometry{};
    // 목록에 남은 번호를 뺀다(메시 제거는 요청보다 먼저라 보통 비어 있다).
    (void)RemoveListedSlot(pending_, slot);
    (void)RemoveListedSlot(updates_, slot);
    (void)freeSlots_.TryPushBack(slot);
}

} // namespace rocks::render
