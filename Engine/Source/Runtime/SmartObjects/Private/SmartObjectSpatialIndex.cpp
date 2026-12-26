#include "SmartObjectSpatialIndex.h"

#include <Core/Move.h>

// Smart Object의 공간 색인이다(Docs/Design/SmartObject 4.7절).
namespace rocks {

namespace {

// 모든 객체가 쓰는 질의 mask다.
constexpr uint32 SmartObjectFilterMask = 1u;
// World 하나의 객체 수 상한이다. 저장소는 쓰는 만큼만 잡는다.
constexpr uint32 SmartObjectMaxCount = 1u << 24;
// 프레임마다 하는 색인 정리 작업 수다. 하지 않아도 찾기 결과는 맞다.
constexpr uint32 SmartObjectMaintenanceOperations = 64u;

// local의 여덟 꼭짓점을 옮겨 모두 담는 상자다.
Box<double> TransformedBounds(const Box<double>& local, const Transform& transform) noexcept {
    constexpr uint32 CornerCount = 8;
    Box<double> bounds = Box<double>::Empty();
    for (uint32 corner = 0; corner < CornerCount; ++corner) {
        const Vec3d point{(corner & 1u) != 0 ? local.max.x : local.min.x,
                          (corner & 2u) != 0 ? local.max.y : local.min.y,
                          (corner & 4u) != 0 ? local.max.z : local.min.z};
        bounds = bounds.ExpandedToInclude(transform.TransformPoint(point));
    }

    return bounds;
}

} // namespace

Result<void> SmartObjectSpatialIndex::Initialize() noexcept {
    spatial::LooseOctreeConfig config;
    config.maxProxies = SmartObjectMaxCount;
    auto created = spatial::LooseOctree::TryCreate(config, allocator_);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    octree_.Emplace(rocks::Move(created.Value()));
    return Result<void>::Success();
}

Result<spatial::SpatialProxyHandle>
SmartObjectSpatialIndex::Add(uint32 object, const Box<double>& local,
                             const Transform& transform) noexcept {
    spatial::SpatialProxyDesc desc;
    desc.bounds = TransformedBounds(local, transform);
    desc.filterMask = SmartObjectFilterMask;
    desc.userValue = object;
    return octree_.Value().TryAdd(desc);
}

Result<void> SmartObjectSpatialIndex::Move(spatial::SpatialProxyHandle proxy,
                                           const Box<double>& local,
                                           const Transform& transform) noexcept {
    return octree_.Value().TryUpdateBounds(proxy, TransformedBounds(local, transform));
}

void SmartObjectSpatialIndex::Remove(spatial::SpatialProxyHandle proxy) noexcept {
    (void)octree_.Value().TryRemove(proxy);
}

Result<void> SmartObjectSpatialIndex::Find(const Box<double>& box,
                                           Array<uint32>& out) const noexcept {
    bool appended = true;
    spatial::SpatialReadScope read(octree_.Value());
    auto queried = read.Reader().QueryBox(
        box, SmartObjectFilterMask, [&](const spatial::SpatialProxyHit& hit) noexcept {
            appended = out.TryPushBack(static_cast<uint32>(hit.userValue)).IsOk();
            return appended ? spatial::QueryControl::Continue : spatial::QueryControl::Stop;
        });
    if (!queried) {
        return Result<void>::Failure(queried.Error());
    }

    return appended ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

void SmartObjectSpatialIndex::Maintain() noexcept {
    (void)octree_.Value().RunMaintenance(
        spatial::MaintenanceBudget::Operations(SmartObjectMaintenanceOperations));
}

} // namespace rocks
