#include "BakePreviewLayout.h"

#include "../IgnisAllocator.h"
#include "../Lightmap/FindPublishLevel.h"

#include <Ignis/BakeExtractResult.h>
#include <IgnisCore/Atlas/PackLightmapAtlases.h>
#include <IgnisCore/Lightmap/BakedAllocationLayers.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <IgnisCore/Lightmap/LightmapLayersOf.h>
#include <IgnisCore/Lightmap/ListRelevantStaticLights.h>
#include <IgnisCore/Preview/BakePreviewTile.h>

namespace rocks::bake_preview {

namespace BakePreviewLayout_cpp {

namespace {

// 미리보기 텍스처의 계수 수다(HQ 둘).
constexpr usize CoefficientCount = 2;

Result<void> ListUnits(const BakeScene& scene, BakePreviewLayout& layout) noexcept {
    auto units = ignis::ListBakeLightmapUnits(scene, detail::IgnisAllocator());
    if (!units) {
        return Result<void>::Failure(units.Error());
    }

    layout.units = Move(units.Value());
    if (auto sized = layout.firstUnits.TryResize(scene.allocations.Size()); !sized) {
        return sized;
    }

    for (usize index = layout.units.Size(); index > 0; --index) {
        layout.firstUnits[layout.units[index - 1].allocation] = static_cast<uint32>(index - 1);
    }

    return Result<void>::Success();
}

Result<void> PlaceAllocations(const BakeExtractResult& extracted, LightmapPreviewDesc& desc,
                              BakePreviewLayout& layout) noexcept {
    const BakeScene& scene = extracted.scene;
    const Array<uint32>& groups = extracted.allocationGroups;
    const uint32 layers =
        ignis::BakedHighQualityLayer | (desc.hasSkyOcclusion ? ignis::BakedSkyOcclusionLayer : 0u);
    Array<ignis::LightmapAtlasRequest> requests(detail::IgnisAllocator());
    for (usize index = 0; index < scene.allocations.Size(); ++index) {
        const BakeAllocation& allocation = scene.allocations[index];
        const uint32 level = bake_publish::FindPublishLevel(
            extracted, extracted.instanceLevels[allocation.instance]);
        if (level == ignis::BakeNoIndex) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const uint32 group = groups.IsEmpty() ? 0u : groups[index];
        const uint32 side = allocation.resolution;
        if (auto pushed =
                requests.TryPushBack(ignis::LightmapAtlasRequest{side, side, layers, level, group});
            !pushed) {
            return pushed;
        }
    }

    ignis::LightmapAtlasLayout atlases(detail::IgnisAllocator());
    const auto maxWidth = static_cast<uint32>(scene.settings.packedLightAndShadowMapTextureSize);
    if (const ErrorCode error = ignis::PackLightmapAtlases(requests.View(), maxWidth, atlases);
        error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    for (const ignis::LightmapAtlasSize& size : atlases.atlases) {
        if (auto pushed = desc.atlases.TryPushBack({size.width, size.height}); !pushed) {
            return pushed;
        }
    }

    layout.placements = Move(atlases.placements);
    return Result<void>::Success();
}

Result<void> ListEntryLights(const BakeScene& scene, Span<const uint32> lights,
                             LightmapPreviewEntry& entry) noexcept {
    for (const uint32 light : lights) {
        if (auto pushed = entry.staticLights.TryPushBack(scene.lights[light].key); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 같은 물체의 할당은 이어진다.
Result<void> AddObject(const BakeScene& scene, const LightBakeKey& key, const Box<double>& bounds,
                       BakePreviewLayout& layout) noexcept {
    if (bounds.IsEmpty()) {
        return Result<void>::Success();
    }

    const Box<double> placed(bounds.min + scene.origin, bounds.max + scene.origin);
    const usize count = layout.objects.Size();
    if (count > 0 && layout.objects[count - 1].key == key) {
        Box<double>& whole = layout.objects[count - 1].bounds;
        whole = whole.Union(placed);
        return Result<void>::Success();
    }

    return layout.objects.TryPushBack(LightBakePreviewObject{key, placed});
}

// 할당은 인스턴스의 번호 순서이고 인스턴스는 (key, subIndex, lod) 순서다. 라이트맵을 받는 것은
// subIndex가 0뿐이라 항목도 (key, lod) 순서가 된다.
Result<void> ListEntries(const BakeScene& scene, BakePreviewLayout& layout,
                         LightmapPreviewDesc& desc) noexcept {
    ignis::RelevantStaticLights lights(detail::IgnisAllocator());
    if (auto listed = ignis::ListAllRelevantStaticLights(scene, lights); !listed) {
        return listed;
    }

    for (usize index = 0; index < scene.allocations.Size(); ++index) {
        const BakeAllocation& allocation = scene.allocations[index];
        const BakeInstance& instance = scene.instances[allocation.instance];
        const ignis::LightmapAtlasPlacement& placement = layout.placements[index];
        const LightmapPreviewDesc::AtlasSize& size = desc.atlases[placement.atlas];
        LightmapPreviewEntry entry(detail::IgnisAllocator());
        entry.key = instance.key;
        entry.lod = instance.lod;
        entry.atlas = placement.atlas;
        entry.mesh = scene.meshes[instance.mesh].asset;
        entry.texCoordIndex = allocation.lightmapUvChannel;
        ignis::LightmapAtlasSize atlas;
        atlas.width = size.width;
        atlas.height = size.height;
        entry.coordinateScaleBias = ignis::LightmapCoordinateScaleBias(
            allocation.resolution, allocation.resolution, placement, atlas);
        if (auto listed = ListEntryLights(scene, lights.Of(static_cast<uint32>(index)), entry);
            !listed) {
            return listed;
        }

        if (auto pushed = desc.entries.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }

        if (auto added = AddObject(scene, instance.key, lights.bounds[index], layout); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace BakePreviewLayout_cpp

BakePreviewLayout::BakePreviewLayout() noexcept
    : placements(detail::IgnisAllocator()), units(detail::IgnisAllocator()),
      firstUnits(detail::IgnisAllocator()), objects(detail::IgnisAllocator()) {
}

uint32 BakePreviewLayout::FindUnit(const ignis::BakePreviewTile& tile) const noexcept {
    if (tile.allocation >= firstUnits.Size()) {
        return ignis::BakeNoIndex;
    }

    const uint32 first = firstUnits[tile.allocation];
    const uint32 end = tile.allocation + 1 < firstUnits.Size() ? firstUnits[tile.allocation + 1]
                                                               : static_cast<uint32>(units.Size());
    // 줄 수와 칸 수가 같다(할당이 정사각이다).
    uint32 columns = 1;
    while (columns * columns < end - first) {
        ++columns;
    }

    const uint32 index =
        first + tile.rect.y / ignis::BakeTileSize * columns + tile.rect.x / ignis::BakeTileSize;
    return index < end && units[index].rect == tile.rect ? index : ignis::BakeNoIndex;
}

Result<void> LayOutBakePreview(const BakeExtractResult& extracted, LightmapPreviewDesc& desc,
                               BakePreviewLayout& layout) noexcept {
    using namespace BakePreviewLayout_cpp;
    const BakeScene& scene = extracted.scene;
    desc.hasSkyOcclusion = ignis::LightmapLayersOf(scene).skyOcclusion;
    const ignis::LightmapQuantization quantization = ignis::LightmapPreviewQuantization();
    for (usize index = 0; index < CoefficientCount; ++index) {
        desc.scaleVectors[index] = quantization.scaleVectors[index];
        desc.addVectors[index] = quantization.addVectors[index];
    }

    // 게시하지 않는 Level의 광원은 게시된 결과대로 그린다.
    for (usize index = 0; index < scene.lights.Size(); ++index) {
        const BakeLight& light = scene.lights[index];
        if (light.mobility != BakeLightMobility::Static ||
            bake_publish::FindPublishLevel(extracted, extracted.lightLevels[index]) ==
                ignis::BakeNoIndex) {
            continue;
        }

        if (auto pushed = desc.staticLights.TryPushBack(light.key); !pushed) {
            return pushed;
        }
    }

    if (auto listed = ListUnits(scene, layout); !listed) {
        return listed;
    }

    if (auto placed = PlaceAllocations(extracted, desc, layout); !placed) {
        return placed;
    }

    return ListEntries(scene, layout, desc);
}

} // namespace rocks::bake_preview
