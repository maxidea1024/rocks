#include <Renderer/VirtualShadowMapList.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowTables.h>
#include <Shared/VirtualShadowPageLayout.h>

namespace rocks::render {

namespace virtual_shadow_map_list {

namespace layout = virtual_shadow_layout;

bool SameAxes(const VirtualShadowProjection& a, const VirtualShadowProjection& b) noexcept {
    return a.axisX == b.axisX && a.axisY == b.axisY && a.axisZ == b.axisZ;
}

// 지역 광원의 투영이 같은가다. 방향, 위치, 원뿔은 첫 맵의 투영에 모두 들어 있다.
bool SameProjection(const VirtualShadowProjection& a, const VirtualShadowProjection& b) noexcept {
    return a.origin == b.origin && SameAxes(a, b) && a.orthographic == b.orthographic &&
           a.scale == b.scale && a.depthRange == b.depthRange && a.nearZ == b.nearZ;
}

} // namespace virtual_shadow_map_list

bool VirtualShadowMapList::Light::IsSmall() const noexcept {
    return idleFrames == 0 && naturalMip == virtual_shadow_layout::VirtualShadowMipCount - 1;
}

VirtualShadowMapList::VirtualShadowMapList(Allocator& allocator) noexcept
    : lights_(allocator), clipmaps_(allocator), previousLights_(allocator),
      previousClipmaps_(allocator), idleLights_(allocator), maps_(allocator),
      previousMaps_(allocator), blocks_(allocator), remaps_(allocator) {
}

void VirtualShadowMapList::Begin(const VirtualShadowSettings& settings) noexcept {
    // 끝맺지 못한 프레임의 맵 번호는 믿을 수 없다.
    if (!finished_) {
        Reset();
    }

    settings_ = ClampVirtualShadowSettings(settings);
    Array<Light> lights = Move(previousLights_);
    previousLights_ = Move(lights_);
    lights_ = Move(lights);
    Array<VirtualShadowClipmapLevel> clipmaps = Move(previousClipmaps_);
    previousClipmaps_ = Move(clipmaps_);
    clipmaps_ = Move(clipmaps);
    Array<VirtualShadowMap> maps = Move(previousMaps_);
    previousMaps_ = Move(maps_);
    maps_ = Move(maps);
    previousBlockCount_ = static_cast<uint32>(blocks_.Size());
    previousLastCamera_ = lastCamera_;
    lights_.Clear();
    clipmaps_.Clear();
    idleLights_.Clear();
    maps_.Clear();
    blocks_.Clear();
    remaps_.Clear();
    flagWords_ = 0;
    loweredLights_ = 0;
    finished_ = false;
}

void VirtualShadowMapList::Reset() noexcept {
    lights_.Clear();
    clipmaps_.Clear();
    previousLights_.Clear();
    previousClipmaps_.Clear();
    idleLights_.Clear();
    maps_.Clear();
    previousMaps_.Clear();
    blocks_.Clear();
    remaps_.Clear();
    previousBlockCount_ = 0;
    flagWords_ = 0;
    loweredLights_ = 0;
    finished_ = false;
}

VirtualShadowMapList::Light VirtualShadowMapList::Describe(const RenderLightDesc& light) noexcept {
    Light out;
    out.clipmap = light.kind == RenderLightKind::Directional;
    out.kind = static_cast<uint32>(light.kind);
    out.channels = light.lightingChannels;
    if (out.clipmap) {
        // 축은 단계와 카메라에 달려 있지 않다.
        out.projection = MakeVirtualShadowClipmapLevel(light, Vec3d(), 0, 0.0).projection;
        out.usesMask = VirtualShadowSourceSine(light) <= VirtualShadowMaxMaskSine;
    } else {
        out.radius = light.attenuationRadius;
        out.projection = MakeVirtualShadowLocalProjection(light, 0);
    }

    return out;
}

bool VirtualShadowMapList::IsSameLight(const Light& a, const Light& b) noexcept {
    using namespace virtual_shadow_map_list;
    return a.kind == b.kind && a.channels == b.channels && a.radius == b.radius &&
           (a.clipmap ? SameAxes(a.projection, b.projection)
                      : SameProjection(a.projection, b.projection));
}

uint64 VirtualShadowMapList::TableBytes(const Light& light) noexcept {
    const VirtualShadowMapCells cells =
        light.clipmap ? VirtualShadowClipmapCells() : VirtualShadowLocalCells(light.firstMip);
    return light.mapCount * cells.Bytes();
}

uint32 VirtualShadowMapList::FindPrevious(uint64 key, uint64 viewKey, bool clipmap,
                                          usize hint) const noexcept {
    // 광원의 차례는 거의 바뀌지 않는다. 지난 프레임에 같은 자리였던 것부터 본다.
    const usize count = previousLights_.Size();
    for (usize step = 0; step < count; ++step) {
        const usize index = (hint + step) % count;
        const Light& light = previousLights_[index];
        if (light.key == key && light.viewKey == viewKey && light.clipmap == clipmap) {
            return static_cast<uint32>(index);
        }
    }

    return NoLight;
}

void VirtualShadowMapList::Continue(Light& light, uint32 previous) const noexcept {
    light.previous = previous;
    if (previous == NoLight) {
        return;
    }

    const Light& before = previousLights_[previous];
    light.deferredSince = before.deferredSince;
    if (IsSameLight(before, light)) {
        light.changes = 0;
        light.stillFrames = math::Min(before.stillFrames + 1, VirtualShadowMovementFrames);
    } else {
        light.changes = math::Min(before.changes + 1, VirtualShadowUncachedChanges);
        light.stillFrames = 0;
    }
}

double VirtualShadowMapList::Movement(uint64 lightKey, uint64 viewKey,
                                      const RenderLightDesc& light) const noexcept {
    Light now = Describe(light);
    Continue(now, FindPrevious(lightKey, viewKey, now.clipmap, lights_.Size()));
    return 1.0 - static_cast<double>(now.stillFrames) / VirtualShadowMovementFrames;
}

Result<uint32> VirtualShadowMapList::AddLocalLight(uint64 lightKey, const RenderLightDesc& light,
                                                   double finestMip, double distance,
                                                   double poolBias) noexcept {
    const uint32 mapCount = VirtualShadowLocalMapCount(light);
    if (finished_ || mapCount == 0 || (!lights_.IsEmpty() && lights_.Last().clipmap)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 previous = FindPrevious(lightKey, 0, false, lights_.Size());
    Light added = Describe(light);
    Continue(added, previous);
    added.key = lightKey;
    added.mapCount = mapCount;
    const Light* const before = previous != NoLight ? &previousLights_[previous] : nullptr;
    added.wantedMip = SelectVirtualShadowFirstMip(
        finestMip, before != nullptr ? before->wantedMip : VirtualShadowNoMip);
    added.naturalMip = SelectVirtualShadowFirstMip(
        finestMip - poolBias, before != nullptr ? before->naturalMip : VirtualShadowNoMip);
    added.firstMip = added.wantedMip;
    added.distance = distance;
    const uint32 index = static_cast<uint32>(lights_.Size());
    // 면마다의 투영은 광원 값에서 다시 만들지 않도록 맵에 바로 넣는다.
    const usize firstMap = maps_.Size();
    if (auto grown = maps_.TryResize(firstMap + mapCount); !grown) {
        return Result<uint32>::Failure(grown.Error());
    }

    if (auto pushed = lights_.TryPushBack(added); !pushed) {
        (void)maps_.TryResize(firstMap);
        return Result<uint32>::Failure(pushed.Error());
    }

    lights_.Last().firstMap = static_cast<uint32>(firstMap);
    for (uint32 face = 0; face < mapCount; ++face) {
        VirtualShadowMap& map = maps_[firstMap + face];
        map.projection = MakeVirtualShadowLocalProjection(light, face);
        map.radius = light.attenuationRadius;
        map.usesStaticLayer = added.UsesStaticLayer();
    }

    return Result<uint32>::Success(index);
}

Result<uint32> VirtualShadowMapList::AddClipmap(uint64 lightKey, uint32 view, uint64 viewKey,
                                                const RenderLightDesc& light,
                                                const Vec3d& camera) noexcept {
    if (finished_ || light.kind != RenderLightKind::Directional || view == VirtualShadowAllViews) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 found = FindPrevious(lightKey, viewKey, true, lights_.Size());
    const Light* const previous = found != NoLight ? &previousLights_[found] : nullptr;
    const double cameraDepth = VirtualShadowCameraDepth(light, camera);
    const uint32 count =
        static_cast<uint32>(settings_.lastClipmapLevel - settings_.firstClipmapLevel + 1);
    Light added = Describe(light);
    Continue(added, found);
    added.key = lightKey;
    added.viewKey = viewKey;
    added.view = view;
    added.camera = camera;
    added.mapCount = count;
    added.firstMap = static_cast<uint32>(maps_.Size());
    added.firstLevel = static_cast<uint32>(clipmaps_.Size());
    const usize levels = clipmaps_.Size();
    const uint32 index = static_cast<uint32>(lights_.Size());
    Result<void> made = maps_.TryResize(added.firstMap + count);
    if (made) {
        made = clipmaps_.TryResize(levels + count);
    }

    if (made) {
        made = lights_.TryPushBack(added);
    }

    if (!made) {
        (void)maps_.TryResize(added.firstMap);
        (void)clipmaps_.TryResize(levels);
        return Result<uint32>::Failure(made.Error());
    }

    for (uint32 step = 0; step < count; ++step) {
        const int32 level = settings_.firstClipmapLevel + static_cast<int32>(step);
        // 깊이 중심은 그 단계의 캐시를 버릴 때까지 그대로 둔다.
        double depth = cameraDepth;
        for (uint32 old = 0; previous != nullptr && old < previous->mapCount; ++old) {
            const VirtualShadowClipmapLevel& before = previousClipmaps_[previous->firstLevel + old];
            if (before.level == level &&
                VirtualShadowDepthHolds(level, cameraDepth, before.depthCenter)) {
                depth = before.depthCenter;
            }
        }

        clipmaps_[levels + step] = MakeVirtualShadowClipmapLevel(light, camera, level, depth);
    }

    const double sourceSine = VirtualShadowSourceSine(light);
    for (uint32 step = 0; step < count; ++step) {
        const VirtualShadowClipmapLevel& level = clipmaps_[levels + step];
        VirtualShadowMap& map = maps_[added.firstMap + step];
        map.projection = level.projection;
        map.clipmap = true;
        map.level = level.level;
        map.view = view;
        map.sourceSine = sourceSine;
        map.usesStaticLayer = added.UsesStaticLayer();
        map.stepsLeft = count - 1 - step;
        if (map.stepsLeft > 0) {
            map.nextOffset = VirtualShadowNextLevelOffset(level, clipmaps_[levels + step + 1]);
        }
    }

    return Result<uint32>::Success(index);
}

void VirtualShadowMapList::SetDetailBias(uint32 light, double bias) noexcept {
    const Light& target = lights_[light];
    for (uint32 number = 0; number < target.mapCount; ++number) {
        maps_[target.firstMap + number].detailBias = bias;
    }
}

void VirtualShadowMapList::SetWorldOffsetShift(uint32 light, int32 shift) noexcept {
    const Light& target = lights_[light];
    ROCKS_ASSERT(target.clipmap);
    for (uint32 number = 0; number < target.mapCount; ++number) {
        VirtualShadowMap& map = maps_[target.firstMap + number];
        map.worldOffsetRange = VirtualShadowWorldOffsetRange(map.level, shift);
    }
}

void VirtualShadowMapList::SetDynamicDepthEnd(uint32 light, double bias) noexcept {
    const Light& target = lights_[light];
    ROCKS_ASSERT(target.clipmap);
    for (uint32 number = 0; number < target.mapCount; ++number) {
        VirtualShadowMap& map = maps_[target.firstMap + number];
        map.dynamicDepthEnd =
            VirtualShadowDynamicDepthEnd(map.projection, target.camera, map.level, bias);
    }
}

void VirtualShadowMapList::SetCoarseOnly(uint32 light) noexcept {
    const Light& target = lights_[light];
    for (uint32 number = 0; number < target.mapCount; ++number) {
        maps_[target.firstMap + number].coarseOnly = true;
    }
}

void VirtualShadowMapList::SetLastCamera(const Vec3d& camera) noexcept {
    lastCamera_ = camera;
}

Result<void>
VirtualShadowMapList::FindMissing(Array<VirtualShadowMissingLight>& out) const noexcept {
    Array<bool> continued(lights_.GetAllocator());
    if (auto sized = continued.TryResize(previousLights_.Size()); !sized) {
        return sized;
    }

    for (const Light& light : lights_) {
        if (light.previous != NoLight) {
            continued[light.previous] = true;
        }
    }

    for (usize index = 0; index < previousLights_.Size(); ++index) {
        if (continued[index]) {
            continue;
        }

        const Light& light = previousLights_[index];
        if (auto pushed = out.TryPushBack({light.key, light.viewKey, static_cast<uint32>(index)});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<bool> VirtualShadowMapList::KeepIdle(const VirtualShadowMissingLight& missing,
                                            const RenderLightDesc& light) noexcept {
    if (finished_ || missing.previous >= previousLights_.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Light kept = previousLights_[missing.previous];
    const Light now = Describe(light);
    if (kept.idleFrames >= VirtualShadowIdleLightFrames || !kept.UsesStaticLayer() ||
        !IsSameLight(kept, now) || kept.usesMask != now.usesMask || kept.deferredSince != 0) {
        return Result<bool>::Success(false);
    }

    Continue(kept, missing.previous);
    kept.view = VirtualShadowAllViews;
    kept.redraws = false;
    ++kept.idleFrames;
    if (auto pushed = idleLights_.TryPushBack(kept); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

Result<uint64> VirtualShadowMapList::AppendIdleLights(uint64 usedBytes) noexcept {
    // 최근에 쉬기 시작한 것부터다.
    idleLights_.Sort([](const Light& left, const Light& right) noexcept {
        return left.idleFrames != right.idleFrames ? left.idleFrames < right.idleFrames
                                                   : left.previous < right.previous;
    });
    for (Light& light : idleLights_) {
        const uint64 bytes = TableBytes(light);
        if (usedBytes + bytes > VirtualShadowTableBudgetBytes) {
            break;
        }

        usedBytes += bytes;
        const uint32 firstMap = static_cast<uint32>(maps_.Size());
        const uint32 firstLevel = static_cast<uint32>(clipmaps_.Size());
        Result<void> added =
            maps_.TryAppend(previousMaps_.View().Slice(light.firstMap, light.mapCount));
        if (added && light.clipmap) {
            added = clipmaps_.TryAppend(
                previousClipmaps_.View().Slice(light.firstLevel, light.mapCount));
        }

        light.firstMap = firstMap;
        light.firstLevel = firstLevel;
        if (added) {
            added = lights_.TryPushBack(light);
        }

        if (!added) {
            return Result<uint64>::Failure(added.Error());
        }

        for (uint32 number = 0; number < light.mapCount; ++number) {
            VirtualShadowMap& map = maps_[firstMap + number];
            map.view = VirtualShadowAllViews;
            map.idle = true;
        }
    }

    return Result<uint64>::Success(usedBytes);
}

void VirtualShadowMapList::RemapLight(usize index) noexcept {
    const Light& light = lights_[index];
    if (light.previous == NoLight) {
        return;
    }

    const Light* const previous = &previousLights_[light.previous];
    if (!IsSameLight(*previous, light) || previous->usesMask != light.usesMask ||
        previous->UsesStaticLayer() != light.UsesStaticLayer()) {
        return;
    }

    if (!light.clipmap) {
        for (uint32 face = 0; face < light.mapCount; ++face) {
            remaps_[previous->firstMap + face] = {light.firstMap + face, IntVec2()};
        }

        return;
    }

    for (uint32 old = 0; old < previous->mapCount; ++old) {
        const VirtualShadowClipmapLevel& before = previousClipmaps_[previous->firstLevel + old];
        const int64 step = int64{before.level} - clipmaps_[light.firstLevel].level;
        if (step < 0 || step >= light.mapCount) {
            continue;
        }

        const VirtualShadowClipmapLevel& now = clipmaps_[light.firstLevel + step];
        IntVec2 shift;
        if (before.depthCenter == now.depthCenter &&
            VirtualShadowClipmapPageShift(before, now, shift)) {
            remaps_[previous->firstMap + old] = {light.firstMap + static_cast<uint32>(step), shift};
        }
    }
}

Result<void> VirtualShadowMapList::SelectFrozenLights() noexcept {
    Array<uint32> waiting(lights_.GetAllocator());
    for (usize index = 0; index < lights_.Size(); ++index) {
        Light& light = lights_[index];
        const Light* const before =
            light.previous != NoLight ? &previousLights_[light.previous] : nullptr;
        // 막 작아졌거나 막 돌아온 광원은 지난 프레임에 낡은 것으로 표시한 페이지를 먼저 다시
        // 그린다.
        light.frozen = settings_.cache && light.IsSmall() && before != nullptr &&
                       before->IsSmall() && light.changes == 0 && before->UsesStaticLayer();
        if (light.deferredSince == 0) {
            continue;
        }

        if (!light.frozen) {
            light.redraws = true;
            light.deferredSince = 0;
        } else if (auto pushed = waiting.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    waiting.Sort([this](uint32 left, uint32 right) noexcept {
        const uint64 leftSince = lights_[left].deferredSince;
        const uint64 rightSince = lights_[right].deferredSince;
        return leftSince != rightSince ? leftSince < rightSince : left < right;
    });
    const usize count = math::Min(waiting.Size(), usize{settings_.maxSmallLightUpdates});
    for (usize index = 0; index < count; ++index) {
        Light& light = lights_[waiting[index]];
        light.frozen = false;
        light.redraws = true;
        light.deferredSince = 0;
    }

    for (const Light& light : lights_) {
        for (uint32 number = 0; number < light.mapCount; ++number) {
            maps_[light.firstMap + number].frozen = light.frozen;
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowMapList::AssignMaps() noexcept {
    uint64 tableCells = 0;
    for (const Light& light : lights_) {
        const VirtualShadowMapCells cells =
            light.clipmap ? VirtualShadowClipmapCells() : VirtualShadowLocalCells(light.firstMip);
        for (uint32 number = 0; number < light.mapCount; ++number) {
            VirtualShadowMap& map = maps_[light.firstMap + number];
            map.firstMip = light.clipmap ? 0 : light.firstMip;
            map.table = static_cast<uint32>(tableCells);
            tableCells += cells.table;
        }
    }

    if (auto sized = blocks_.TryResize(tableCells / virtual_shadow_layout::VirtualShadowBlockCells);
        !sized) {
        return sized;
    }

    // 플래그 버퍼는 페이지 사각형, 맵마다의 플래그 피라미드, mask 피라미드의 차례다.
    uint64 words = maps_.Size() * virtual_shadow_layout::VirtualShadowMapRectWords;
    for (usize number = 0; number < maps_.Size(); ++number) {
        VirtualShadowMap& map = maps_[number];
        VirtualShadowMapCells cells =
            map.clipmap ? VirtualShadowClipmapCells() : VirtualShadowLocalCells(map.firstMip);
        if (map.sourceSine > VirtualShadowMaxMaskSine) {
            cells.mask = 0;
        }

        map.pageFlags = static_cast<uint32>(words);
        words += cells.flags;
        map.mask =
            cells.mask != 0 ? static_cast<uint32>(words) : virtual_shadow_layout::VirtualShadowNone;
        words += uint64{cells.mask} * virtual_shadow_layout::VirtualShadowMaskWords;
        const uint32 firstBlock = map.table / virtual_shadow_layout::VirtualShadowBlockCells;
        const uint32 blockCount = cells.table / virtual_shadow_layout::VirtualShadowBlockCells;
        for (uint32 block = 0; block < blockCount; ++block) {
            blocks_[firstBlock + block] = static_cast<uint32>(number);
        }
    }

    flagWords_ = static_cast<uint32>(words);
    return Result<void>::Success();
}

Result<void> VirtualShadowMapList::Finish() noexcept {
    if (finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 지역 광원은 모두 방향광보다 앞에 있어 요청의 번호가 광원의 번호다.
    Array<VirtualShadowTableRequest> requests(lights_.GetAllocator());
    uint64 localBytes = 0;
    uint64 clipmapBytes = 0;
    for (const Light& light : lights_) {
        (light.clipmap ? clipmapBytes : localBytes) += TableBytes(light);
        if (light.clipmap) {
            continue;
        }

        if (auto pushed = requests.TryPushBack({light.mapCount, light.wantedMip, light.distance});
            !pushed) {
            return pushed;
        }
    }

    auto used = AppendIdleLights(localBytes + clipmapBytes);
    if (!used) {
        return Result<void>::Failure(used.Error());
    }

    auto lowered = FitVirtualShadowTables(requests.View(), used.Value() - localBytes,
                                          VirtualShadowTableBudgetBytes, lights_.GetAllocator());
    if (!lowered) {
        return Result<void>::Failure(lowered.Error());
    }

    for (usize index = 0; index < requests.Size(); ++index) {
        lights_[index].firstMip = requests[index].firstMip;
    }

    loweredLights_ = lowered.Value();
    if (auto selected = SelectFrozenLights(); !selected) {
        return selected;
    }

    if (auto sized = remaps_.TryResize(previousMaps_.Size()); !sized) {
        return sized;
    }

    for (VirtualShadowMapRemap& remap : remaps_) {
        remap = {virtual_shadow_layout::VirtualShadowNone, IntVec2()};
    }

    if (auto assigned = AssignMaps(); !assigned) {
        return assigned;
    }

    for (usize index = 0; index < lights_.Size(); ++index) {
        RemapLight(index);
    }

    ++serial_;
    finished_ = true;
    return Result<void>::Success();
}

uint32 VirtualShadowMapList::FirstMap(uint32 light) const noexcept {
    return lights_[light].firstMap;
}

uint32 VirtualShadowMapList::MapCount(uint32 light) const noexcept {
    return lights_[light].mapCount;
}

uint64 VirtualShadowMapList::ViewKey(uint32 light) const noexcept {
    return lights_[light].viewKey;
}

bool VirtualShadowMapList::IsFrozen(uint32 light) const noexcept {
    return lights_[light].frozen;
}

bool VirtualShadowMapList::Redraws(uint32 light) const noexcept {
    return lights_[light].redraws;
}

void VirtualShadowMapList::Defer(uint32 light) noexcept {
    Light& target = lights_[light];
    if (target.IsSmall() && target.deferredSince == 0) {
        target.deferredSince = serial_;
    }
}

uint32 VirtualShadowMapList::DeferredLights() const noexcept {
    uint32 count = 0;
    for (const Light& light : lights_) {
        count += light.deferredSince != 0 ? 1u : 0u;
    }

    return count;
}

uint32 VirtualShadowMapList::SmallLights() const noexcept {
    uint32 count = 0;
    for (const Light& light : lights_) {
        count += light.IsSmall() ? 1u : 0u;
    }

    return count;
}

uint32 VirtualShadowMapList::FirstReadMapOf(const Light& light, uint32 blockCount) const noexcept {
    using namespace virtual_shadow_layout;
    static_assert(VirtualShadowBlockCells % VirtualShadowMapWords == 0);
    return blockCount * (VirtualShadowBlockCells / VirtualShadowMapWords) + light.firstMap;
}

uint32 VirtualShadowMapList::FirstReadMap(uint32 light) const noexcept {
    return FirstReadMapOf(lights_[light], static_cast<uint32>(blocks_.Size()));
}

bool VirtualShadowMapList::KeepsCoarsePages(const Light& previous) const noexcept {
    // 거친 페이지는 2 × 2다.
    const auto stays = [](int32 page, int32 shift) noexcept {
        return page + shift >= 0 &&
               page + 1 + shift < static_cast<int32>(virtual_shadow_layout::VirtualShadowMapPages);
    };
    for (uint32 step = 0; step < previous.mapCount; ++step) {
        const VirtualShadowClipmapLevel& level = previousClipmaps_[previous.firstLevel + step];
        const bool coarse =
            step + 1 == previous.mapCount || (level.level >= VirtualShadowFirstCoarseLevel &&
                                              level.level <= VirtualShadowLastCoarseLevel);
        if (!coarse) {
            continue;
        }

        const IntVec2 page = VirtualShadowPagesAround(level.projection, previous.camera);
        const VirtualShadowMapRemap& remap = remaps_[previous.firstMap + step];
        if (remap.map == virtual_shadow_layout::VirtualShadowNone ||
            !stays(page.x, remap.shift.x) || !stays(page.y, remap.shift.y)) {
            return false;
        }
    }

    return true;
}

VirtualShadowPreviousMaps VirtualShadowMapList::Previous(uint32 light) const noexcept {
    VirtualShadowPreviousMaps out;
    const Light& now = lights_[light];
    if (!now.clipmap || now.previous == NoLight) {
        return out;
    }

    // 쉬던 광원은 지난 표에 페이지가 없다.
    const Light& previous = previousLights_[now.previous];
    if (previous.idleFrames != 0) {
        return out;
    }

    out.firstReadMap = FirstReadMapOf(previous, previousBlockCount_);
    out.camera = previousLastCamera_;
    out.survivesFirstRun = KeepsCoarsePages(previous);
    return out;
}

} // namespace rocks::render
