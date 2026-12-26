#include <Renderer/RayGeometryCache.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

RayGeometryCache::RayGeometryCache(Allocator& allocator) noexcept
    : slots_(allocator), freeSlots_(allocator), slotOfMesh_(allocator), pending_(allocator),
      triangles_(allocator, MaxRayTriangles), listedRequest_(allocator) {
}

void RayGeometryCache::BeginRequests(uint64 frame) noexcept {
    pending_.Clear();
    ++request_;
    if (frame_ == frame) {
        return;
    }

    frame_ = frame;
    builtCount_ = 0;
    builtTriangles_ = 0;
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

    if (auto reserved = pending_.TryEnsureCapacity(pending_.Size() + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (slot == NoRayGeometry) {
        uint64 triangleCount = 0;
        uint32 sectionCount = 0;
        for (const RenderMeshSection& section : mesh.sections) {
            triangleCount += section.indexCount / 3;
            sectionCount += section.indexCount != 0 ? 1u : 0u;
        }

        while (slotOfMesh_.Size() <= meshIndex) {
            if (auto pushed = slotOfMesh_.TryPushBack(NoRayGeometry); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }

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
        geometry.mesh = id;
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
                               "The ray scene holds at most {Limit} triangles; meshes beyond that "
                               "are not traced (reported once)",
                               MaxRayTriangles);
                }

                return Result<uint32>::Success(NoRayGeometry);
            }

            geometry.firstTriangle = first.Value();
            geometry.triangleCount = static_cast<uint32>(triangleCount);
            geometry.state = RayGeometryState::Pending;
        }

        geometry.serial = nextSerial_++;
        slot = freeSlots_.Last();
        (void)freeSlots_.TryResize(freeSlots_.Size() - 1);
        slots_[slot] = geometry;
        listedRequest_[slot] = 0;
        slotOfMesh_[meshIndex] = slot;
    }

    RayGeometry& geometry = slots_[slot];
    geometry.requestedFrame = frame;
    if (geometry.state == RayGeometryState::Pending && listedRequest_[slot] != request_) {
        listedRequest_[slot] = request_;
        (void)pending_.TryPushBack(slot);
    }

    return Result<uint32>::Success(slot);
}

bool RayGeometryCache::CanBuild(uint32 slot) const noexcept {
    return builtCount_ == 0 ||
           uint64{builtTriangles_} + slots_[slot].triangleCount <= uint64{budget_};
}

void RayGeometryCache::MarkBuilt(uint32 slot) noexcept {
    ROCKS_ASSERT(slots_[slot].state == RayGeometryState::Pending);
    slots_[slot].state = RayGeometryState::Built;
    ++builtCount_;
    builtTriangles_ += slots_[slot].triangleCount;
}

void RayGeometryCache::MarkUnusable(uint32 slot) noexcept {
    slots_[slot].state = RayGeometryState::Unusable;
}

void RayGeometryCache::ResetBuilds() noexcept {
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        if (slots_[slot].state != RayGeometryState::Built) {
            continue;
        }

        slots_[slot].state = RayGeometryState::Pending;
        // 이번 적용이 요청한 것은 이번 프레임에 바로 다시 빌드한다.
        if (slots_[slot].requestedFrame == frame_ && listedRequest_[slot] != request_ &&
            pending_.TryPushBack(slot)) {
            listedRequest_[slot] = request_;
        }
    }
}

void RayGeometryCache::RemoveMesh(RenderMeshId id) noexcept {
    const uint32 meshIndex = id.slot.index;
    if (meshIndex < slotOfMesh_.Size() && slotOfMesh_[meshIndex] != NoRayGeometry &&
        slots_[slotOfMesh_[meshIndex]].mesh == id) {
        Release(slotOfMesh_[meshIndex]);
    }
}

void RayGeometryCache::Clear() noexcept {
    for (uint32 slot = 0; slot < SlotCount(); ++slot) {
        if (slots_[slot].state != RayGeometryState::Free) {
            Release(slot);
        }
    }

    pending_.Clear();
}

void RayGeometryCache::Release(uint32 slot) noexcept {
    RayGeometry& geometry = slots_[slot];
    slotOfMesh_[geometry.mesh.slot.index] = NoRayGeometry;
    if (geometry.triangleCount != 0) {
        triangles_.Free(geometry.firstTriangle, geometry.triangleCount);
    }

    geometry = RayGeometry{};
    // 기다리는 목록에 남은 번호를 뺀다(메시 제거는 요청보다 먼저라 보통 비어 있다).
    for (usize index = pending_.Size(); index-- > 0;) {
        if (pending_[index] == slot) {
            (void)pending_.TryRemoveAt(index);
        }
    }

    (void)freeSlots_.TryPushBack(slot);
}

} // namespace rocks::render
