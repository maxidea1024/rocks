#include <Renderer/VirtualShadowMapList.h>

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

// 지역 광원의 내용을 이어 쓸 수 있는가다. 방향, 위치, 원뿔, 반경은 첫 맵의 투영에 모두 들어 있다.
bool SameProjection(const VirtualShadowProjection& a, const VirtualShadowProjection& b) noexcept {
    return a.origin == b.origin && a.axisX == b.axisX && a.axisY == b.axisY && a.axisZ == b.axisZ &&
           a.orthographic == b.orthographic && a.scale == b.scale && a.depthRange == b.depthRange &&
           a.nearZ == b.nearZ;
}

} // namespace virtual_shadow_map_list

VirtualShadowMapList::VirtualShadowMapList(Allocator& allocator) noexcept
    : lights_(allocator), clipmaps_(allocator), previousLights_(allocator),
      previousClipmaps_(allocator), maps_(allocator), blocks_(allocator), remaps_(allocator) {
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
    previousMapCount_ = static_cast<uint32>(maps_.Size());
    previousBlockCount_ = static_cast<uint32>(blocks_.Size());
    previousLastCamera_ = lastCamera_;
    lights_.Clear();
    clipmaps_.Clear();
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
    maps_.Clear();
    blocks_.Clear();
    remaps_.Clear();
    previousMapCount_ = 0;
    previousBlockCount_ = 0;
    flagWords_ = 0;
    loweredLights_ = 0;
    finished_ = false;
}

const VirtualShadowMapList::Light* VirtualShadowMapList::FindPrevious(uint64 key, uint64 viewKey,
                                                                      bool clipmap,
                                                                      usize hint) const noexcept {
    // 광원의 차례는 거의 바뀌지 않는다. 지난 프레임에 같은 자리였던 것부터 본다.
    const usize count = previousLights_.Size();
    for (usize step = 0; step < count; ++step) {
        const Light& light = previousLights_[(hint + step) % count];
        if (light.key == key && light.viewKey == viewKey && light.clipmap == clipmap) {
            return &light;
        }
    }

    return nullptr;
}

Result<uint32> VirtualShadowMapList::AddLocalLight(uint64 lightKey, const RenderLightDesc& light,
                                                   double finestMip, double distance) noexcept {
    const uint32 mapCount = VirtualShadowLocalMapCount(light);
    if (finished_ || mapCount == 0 || (!lights_.IsEmpty() && lights_.Last().clipmap)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const Light* const previous = FindPrevious(lightKey, 0, false, lights_.Size());
    Light added;
    added.key = lightKey;
    added.kind = static_cast<uint32>(light.kind);
    added.channels = light.lightingChannels;
    added.mapCount = mapCount;
    added.wantedMip = SelectVirtualShadowFirstMip(
        finestMip, previous != nullptr ? previous->wantedMip : VirtualShadowNoMip);
    added.firstMip = added.wantedMip;
    added.distance = distance;
    added.projection = MakeVirtualShadowLocalProjection(light, 0);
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
        maps_[firstMap + face].projection = MakeVirtualShadowLocalProjection(light, face);
        maps_[firstMap + face].radius = light.attenuationRadius;
    }

    return Result<uint32>::Success(index);
}

Result<uint32> VirtualShadowMapList::AddClipmap(uint64 lightKey, uint32 view, uint64 viewKey,
                                                const RenderLightDesc& light,
                                                const Vec3d& camera) noexcept {
    if (finished_ || light.kind != RenderLightKind::Directional || view == VirtualShadowAllViews) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const Light* const previous = FindPrevious(lightKey, viewKey, true, lights_.Size());
    const double cameraDepth = VirtualShadowCameraDepth(light, camera);
    const uint32 count =
        static_cast<uint32>(settings_.lastClipmapLevel - settings_.firstClipmapLevel + 1);
    Light added;
    added.key = lightKey;
    added.viewKey = viewKey;
    added.view = view;
    added.clipmap = true;
    added.kind = static_cast<uint32>(light.kind);
    added.channels = light.lightingChannels;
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

    const double maskRadius = VirtualShadowMaskRadius(light);
    for (uint32 step = 0; step < count; ++step) {
        const VirtualShadowClipmapLevel& level = clipmaps_[levels + step];
        VirtualShadowMap& map = maps_[added.firstMap + step];
        map.projection = level.projection;
        map.clipmap = true;
        map.level = level.level;
        map.view = view;
        map.maskRadius = maskRadius;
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

void VirtualShadowMapList::SetCoarseOnly(uint32 light) noexcept {
    const Light& target = lights_[light];
    for (uint32 number = 0; number < target.mapCount; ++number) {
        maps_[target.firstMap + number].coarseOnly = true;
    }
}

void VirtualShadowMapList::SetLastCamera(const Vec3d& camera) noexcept {
    lastCamera_ = camera;
}

void VirtualShadowMapList::RemapLight(usize index) noexcept {
    const Light& light = lights_[index];
    const Light* const previous = FindPrevious(light.key, light.viewKey, light.clipmap, index);
    if (previous == nullptr || previous->kind != light.kind ||
        previous->channels != light.channels) {
        return;
    }

    if (!light.clipmap) {
        if (previous->mapCount == light.mapCount &&
            virtual_shadow_map_list::SameProjection(previous->projection,
                                                    maps_[light.firstMap].projection)) {
            for (uint32 face = 0; face < light.mapCount; ++face) {
                remaps_[previous->firstMap + face] = {light.firstMap + face, IntVec2()};
            }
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
        const bool turned = before.projection.axisX != now.projection.axisX ||
                            before.projection.axisY != now.projection.axisY ||
                            before.projection.axisZ != now.projection.axisZ;
        IntVec2 shift;
        if (!turned && before.depthCenter == now.depthCenter &&
            VirtualShadowClipmapPageShift(before, now, shift)) {
            remaps_[previous->firstMap + old] = {light.firstMap + static_cast<uint32>(step), shift};
        }
    }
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
        if (map.maskRadius > VirtualShadowMaxMaskRadius) {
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

    Array<VirtualShadowTableRequest> requests(lights_.GetAllocator());
    uint64 clipmapBytes = 0;
    for (const Light& light : lights_) {
        if (light.clipmap) {
            clipmapBytes += light.mapCount * VirtualShadowClipmapCells().Bytes();
        } else if (auto pushed =
                       requests.TryPushBack({light.mapCount, light.wantedMip, light.distance});
                   !pushed) {
            return pushed;
        }
    }

    auto lowered = FitVirtualShadowTables(requests.View(), clipmapBytes,
                                          VirtualShadowTableBudgetBytes, lights_.GetAllocator());
    if (!lowered) {
        return Result<void>::Failure(lowered.Error());
    }

    // 지역 광원은 모두 방향광보다 앞에 있다.
    for (usize index = 0; index < requests.Size(); ++index) {
        lights_[index].firstMip = requests[index].firstMip;
    }

    loweredLights_ = lowered.Value();
    if (auto sized = remaps_.TryResize(previousMapCount_); !sized) {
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

uint32 VirtualShadowMapList::FirstReadMapOf(const Light& light, uint32 blockCount) const noexcept {
    using namespace virtual_shadow_layout;
    static_assert(VirtualShadowBlockCells % VirtualShadowMapWords == 0);
    return blockCount * (VirtualShadowBlockCells / VirtualShadowMapWords) + light.firstMap;
}

uint32 VirtualShadowMapList::FirstReadMap(uint32 light) const noexcept {
    return FirstReadMapOf(lights_[light], static_cast<uint32>(blocks_.Size()));
}

bool VirtualShadowMapList::KeepsCoarsePages(const Light& previous) const noexcept {
    // 가장 넓은 거친 페이지(4 × 4)의 자리다. 풀이 작아 좁게 둔 프레임에는 조금 엄격할 뿐이다.
    constexpr int32 FirstPage =
        static_cast<int32>(virtual_shadow_layout::VirtualShadowMapPages / 2) - 2;
    constexpr int32 LastPage = FirstPage + 3;
    const auto stays = [](int32 shift) noexcept {
        return FirstPage + shift >= 0 &&
               LastPage + shift < static_cast<int32>(virtual_shadow_layout::VirtualShadowMapPages);
    };
    for (uint32 step = 0; step < previous.mapCount; ++step) {
        const bool coarse =
            previousClipmaps_[previous.firstLevel + step].level >= VirtualShadowFirstCoarseLevel ||
            step + 1 == previous.mapCount;
        const VirtualShadowMapRemap& remap = remaps_[previous.firstMap + step];
        if (coarse && (remap.map == virtual_shadow_layout::VirtualShadowNone ||
                       !stays(remap.shift.x) || !stays(remap.shift.y))) {
            return false;
        }
    }

    return true;
}

VirtualShadowPreviousMaps VirtualShadowMapList::Previous(uint32 light) const noexcept {
    VirtualShadowPreviousMaps out;
    const Light& now = lights_[light];
    const Light* const previous =
        now.clipmap ? FindPrevious(now.key, now.viewKey, true, light) : nullptr;
    if (previous == nullptr) {
        return out;
    }

    out.firstReadMap = FirstReadMapOf(*previous, previousBlockCount_);
    out.camera = previousLastCamera_;
    out.survivesFirstRun = KeepsCoarsePages(*previous);
    return out;
}

} // namespace rocks::render
