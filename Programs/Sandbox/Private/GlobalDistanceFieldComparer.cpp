#include "GlobalDistanceFieldComparer.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <Platform/PlatformMath.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/MeshDistanceFieldSampling.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <Shared/GlobalDistanceFieldLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;
using shader::ShaderFloat4;

namespace {

constexpr uint32 PageVoxels = render::GlobalDistanceFieldPageSize *
                              render::GlobalDistanceFieldPageSize *
                              render::GlobalDistanceFieldPageSize;
constexpr uint32 AtlasSide = render::GlobalDistanceFieldAtlasPagesPerAxis;
// 바이트 하나의 거리(영향 반경 대비)다.
constexpr double EncodedStep = 2.0 / 255.0;
// voxel을 이만큼씩 건너 견준다(축의 voxel 수와 서로소라 자리가 고루 섞인다).
constexpr uint32 VoxelStride = 3;

double GapToBox(const Vec3d& position, const Box<double>& bounds) noexcept {
    const Vec3d center = bounds.Center();
    const Vec3d half = bounds.HalfExtents();
    const Vec3d gap(math::Max(math::Abs(position.x - center.x) - half.x, 0.0),
                    math::Max(math::Abs(position.y - center.y) - half.y, 0.0),
                    math::Max(math::Abs(position.z - center.z) - half.z, 0.0));
    return gap.Length();
}

// atlas에서 page의 texel 하나의 번호다.
usize AtlasIndex(uint32 number, uint32 pageSize, const uint32 (&texel)[3]) noexcept {
    const usize side = usize{AtlasSide} * pageSize;
    const usize x = usize{number % AtlasSide} * pageSize + texel[0];
    const usize y = usize{number / AtlasSide % AtlasSide} * pageSize + texel[1];
    const usize z = usize{number / (AtlasSide * AtlasSide)} * pageSize + texel[2];
    return (z * side + y) * side + x;
}

// 셰이더 PropagateGlobalFieldDistance와 같다.
double PropagateDistance(double center, const double (&nearest)[3]) noexcept {
    constexpr double Step = 1.0 / (2.0 * render::GlobalDistanceFieldInfluenceVoxels);
    const double smallest = math::Min(nearest[0], math::Min(nearest[1], nearest[2]));
    const double largest = math::Max(nearest[0], math::Max(nearest[1], nearest[2]));
    const double middle = nearest[0] + nearest[1] + nearest[2] - smallest - largest;
    double value = math::Min(center, smallest + Step);
    const double pairSum = smallest + middle;
    const double pairRoot =
        pairSum * pairSum - 2.0 * (smallest * smallest + middle * middle - Step * Step);
    if (pairRoot >= 0.0) {
        value = math::Min(value, 0.5 * (pairSum + math::Sqrt(pairRoot)));
    }

    const double sum = pairSum + largest;
    const double root =
        sum * sum - 3.0 * (smallest * smallest + middle * middle + largest * largest - Step * Step);
    if (root >= 0.0) {
        value = math::Min(value, (sum + math::Sqrt(root)) / 3.0);
    }

    return value;
}

template <typename T>
bool ReadWords(graphics::Device& device, const render::RenderHandleTable& handles,
               render::RenderHandle handle, Array<T>& out, usize count) noexcept {
    auto buffer = handles.Buffer(handle);
    return buffer && out.TryResize(count) &&
           device
               .ReadBuffer(buffer.Value(), 0,
                           Span<uint8>(reinterpret_cast<uint8*>(out.Data()), count * sizeof(T)))
               .IsOk();
}

bool ReadVolume(graphics::Device& device, const render::RenderHandleTable& handles,
                render::RenderHandle handle, Array<uint8>& out, usize count) noexcept {
    auto texture = handles.Texture(handle);
    return texture && out.TryResize(count) &&
           device.ReadTexture(texture.Value(), 0, 0, Span<uint8>(out.Data(), out.Size())).IsOk();
}

} // namespace

GlobalDistanceFieldComparer::GlobalDistanceFieldComparer(
    Allocator& allocator, Span<const UniquePtr<FieldMesh>> meshes) noexcept
    : meshes_(meshes), pageTable_(allocator), freePages_(allocator), pageObjects_(allocator),
      pageAtlas_(allocator), coverageAtlas_(allocator), mip_(allocator), rows_(allocator),
      objects_(allocator), candidates_(allocator), terrains_(allocator), terrainRows_(allocator),
      pageTerrains_(allocator), mipValues_{Array<double>(allocator), Array<double>(allocator)} {
}

bool GlobalDistanceFieldComparer::Read(
    graphics::Device& device, const render::RenderHandleTable& handles,
    const render::GlobalDistanceFieldHandles& resources,
    const render::GlobalDistanceFieldClipmaps& clipmaps) noexcept {
    layout_ = clipmaps.Layout();
    for (uint32 clipmap = 0; clipmap < layout_.clipmapCount; ++clipmap) {
        placed_[clipmap] = clipmaps.Clipmap(clipmap);
    }

    const usize tables = layout_.layers == 1 ? 1 : 3;
    const usize mipTexels = usize{layout_.mipResolution} * layout_.mipResolution *
                            layout_.mipResolution * layout_.clipmapCount;
    constexpr usize CoverageTexels = usize{render::GlobalDistanceFieldCoveragePageSize} *
                                     render::GlobalDistanceFieldCoveragePageSize *
                                     render::GlobalDistanceFieldCoveragePageSize;
    static_assert(render::GlobalDistanceFieldObjectsPerCell == 4);
    pageObjects_.Clear();
    if (layout_.objectGrid &&
        !ReadWords(device, handles, resources.pageObjects, pageObjects_,
                   usize{layout_.AtlasPages()} * render::GlobalDistanceFieldObjectCells *
                       render::GlobalDistanceFieldObjectsPerCell)) {
        return false;
    }

    return ReadWords(device, handles, resources.pageTable, pageTable_,
                     tables * layout_.clipmapCount * layout_.PagesPerClipmap()) &&
           ReadWords(device, handles, resources.freePages, freePages_,
                     usize{layout_.AtlasPages()} + 1) &&
           ReadVolume(device, handles, resources.pageAtlas, pageAtlas_,
                      usize{layout_.AtlasPages()} * PageVoxels) &&
           ReadVolume(device, handles, resources.coverageAtlas, coverageAtlas_,
                      usize{layout_.AtlasPages()} * CoverageTexels) &&
           ReadVolume(device, handles, resources.mip, mip_, mipTexels);
}

bool GlobalDistanceFieldComparer::CollectObjects(const render::RendererDistanceFields& fields,
                                                 render::RenderSceneId scene) noexcept {
    const render::DistanceFieldScene* objects = fields.FindScene(scene);
    objects_.Clear();
    rows_.Clear();
    const render::TerrainFieldScene* terrains = fields.FindTerrains(scene);
    terrains_.Clear();
    if (objects == nullptr || terrains == nullptr || !rows_.TryAppend(objects->Rows()) ||
        !terrains_.TryAppend(terrains->Entries())) {
        return false;
    }

    for (uint32 index = 0; index < objects->ObjectCount(); ++index) {
        const uint32 asset = objects->AssetOf(index);
        Object object;
        object.row = index;
        while (object.mesh < meshes_.Size() && fields.Streaming().AssetOf(object.mesh) != asset) {
            ++object.mesh;
        }

        if (object.mesh == meshes_.Size()) {
            return false;
        }

        const ShaderFloat4* row =
            rows_.Data() + usize{index} * render::DistanceFieldObjectFloat4Count;
        const uint32 flags = static_cast<uint32>(row[render::DistanceFieldObjectCenterHigh].w);
        if ((flags & (render::DistanceFieldObjectVisible |
                      render::DistanceFieldObjectIndirectWhileHidden)) == 0) {
            continue;
        }

        const ShaderFloat4& high = row[render::DistanceFieldObjectCenterHigh];
        const ShaderFloat4& low = row[render::DistanceFieldObjectCenterLow];
        const ShaderFloat4& extent = row[render::DistanceFieldObjectExtent];
        const ShaderFloat4& scale = row[render::DistanceFieldObjectVolumeScale];
        const Vec3d center = Vec3d(high.x, high.y, high.z) + Vec3d(low.x, low.y, low.z);
        const Vec3d half(extent.x, extent.y, extent.z);
        object.bounds.min = center - half;
        object.bounds.max = center + half;
        object.radius = low.w;
        object.sceneRow = static_cast<uint32>(static_cast<int32>(extent.w));
        object.resident = fields.Streaming().ResidentMips(asset);
        object.moving = (flags & render::DistanceFieldObjectOftenMoving) != 0;
        object.twoSided = meshes_[object.mesh]->storage.desc.mostlyTwoSided;

        // 보간 가중 8 bit의 오차는 축마다 1/256 voxel이고, 다른 mip을 고르면 거친 voxel 하나까지
        // 다르다.
        const Span<const render::MeshDistanceFieldMipBytes> mips = meshes_[object.mesh]->Views();
        const double voxel = static_cast<double>(mips[mips.Size() - 1].mip.maxDistance) /
                             static_cast<double>(MeshDistanceFieldBandVoxels);
        const double scales = static_cast<double>(scale.x) + scale.y + scale.z;
        object.tolerance = (voxel * (3.0 / 256.0) + 2.0e-4) * scales;
        object.mipTolerance = voxel * scales;
        if (!objects_.TryPushBack(object)) {
            return false;
        }
    }

    return true;
}

bool GlobalDistanceFieldComparer::CollectCandidates(uint32 clipmap, uint32 layer,
                                                    const Vec3d& center,
                                                    double pageExtent) noexcept {
    // float로 거른 결과와 갈리지 않게 조금 더 본다.
    const double influence = layout_.InfluenceRadius(clipmap) * 1.001;
    candidates_.Clear();
    for (uint32 index = 0; index < objects_.Size(); ++index) {
        const Object& object = objects_[index];
        // 움직이는 층의 page는 움직이지 않는 것도 담지만, 움직이는 것이 가까워야 있다.
        const bool layered = layer == render::GlobalDistanceFieldLayerAll ||
                             object.moving == (layer == render::GlobalDistanceFieldLayerMoving);
        const Box<double> grown = object.bounds.ExpandedBy(Vec3d::Splat(pageExtent));
        if (layered && object.radius > placed_[clipmap].minObjectRadius &&
            GapToBox(center, grown) < influence && !candidates_.TryPushBack(index)) {
            return false;
        }
    }

    // 지형은 움직이지 않는 층에 든다.
    pageTerrains_.Clear();
    if (layer != render::GlobalDistanceFieldLayerMoving) {
        for (uint32 index = 0; index < terrains_.Size(); ++index) {
            const Box<double> grown = terrains_[index].bounds.ExpandedBy(Vec3d::Splat(pageExtent));
            if (GapToBox(center, grown) < influence && !pageTerrains_.TryPushBack(index)) {
                return false;
            }
        }
    }

    return true;
}

bool GlobalDistanceFieldComparer::PackTerrains(uint32 clipmap) noexcept {
    if (!terrainRows_.TryResize(terrains_.Size() * render::GlobalFieldTerrainRowFloat4s)) {
        return false;
    }

    for (usize index = 0; index < terrains_.Size(); ++index) {
        render::PackGlobalFieldTerrain(terrains_[index], placed_[clipmap].center,
                                       terrainThickness_ * layout_.VoxelSize(clipmap),
                                       terrainRows_.Data() +
                                           index * render::GlobalFieldTerrainRowFloat4s);
    }

    return true;
}

uint32
GlobalDistanceFieldComparer::HitTerrains(uint32 clipmap, const Vec3d& position, double reach,
                                         bool forCards,
                                         TerrainHit (&hits)[MaxTerrainBatches]) const noexcept {
    // 이만큼(voxel) 옮긴 네 점의 거리가 이보다 많이 다르면 그 자리에서 튄다.
    constexpr double Nudge = 0.02;
    constexpr double TornStep = 0.08;
    // 상자까지의 거리가 reach와 이만큼(voxel) 안으로 같으면 셰이더의 float 반올림이 지형을 볼지
    // 정한다. 기울어진 표면까지의 거리는 상자까지의 거리보다 짧아 두 경우의 값이 다르다.
    constexpr double ReachTie = 1.0e-3;
    const double voxel = layout_.VoxelSize(clipmap);
    const Vec3d relative = position - placed_[clipmap].center;
    uint32 count = 0;
    const render::TerrainFieldEntry* previous = nullptr;
    for (const uint32 index : pageTerrains_) {
        const render::TerrainFieldEntry& entry = terrains_[index];
        if (previous == nullptr || !(previous->heightmap == entry.heightmap) ||
            !(previous->holes == entry.holes)) {
            if (count == MaxTerrainBatches) {
                break;
            }

            hits[count++] = TerrainHit{};
        }

        previous = &entry;
        TerrainHit& hit = hits[count - 1];
        const double gap = GapToBox(position, entry.bounds);
        const bool tied = math::Abs(gap - reach) < ReachTie * voxel;
        if (hit.found || !(forCards ? entry.hasCard : entry.inDistanceField) ||
            (gap >= reach && !tied)) {
            continue;
        }

        const ShaderFloat4* row =
            terrainRows_.Data() + usize{index} * render::GlobalFieldTerrainRowFloat4s;
        const auto at = [&](double x, double y, double z) noexcept {
            return render::DistanceToGlobalFieldTerrain(row, terrainImages_, voxel,
                                                        relative + Vec3d(x, y, z) * voxel);
        };
        const render::GlobalFieldTerrainDistance center = at(0.0, 0.0, 0.0);
        const render::GlobalFieldTerrainDistance around[] = {
            at(Nudge, Nudge, Nudge), at(-Nudge, -Nudge, Nudge), at(-Nudge, Nudge, -Nudge),
            at(Nudge, -Nudge, -Nudge)};
        for (const render::GlobalFieldTerrainDistance& nudged : around) {
            hit.torn = hit.torn || (tied && center.found) || nudged.found != center.found ||
                       math::Abs(nudged.distance - center.distance) > TornStep * voxel;
        }

        hit.found = center.found;
        hit.distance = center.distance;
        hit.sceneRow = entry.gpuRow;
    }

    return count;
}

GlobalDistanceFieldComparer::Expected
GlobalDistanceFieldComparer::Evaluate(uint32 clipmap, const Vec3d& position) const noexcept {
    const double influence = layout_.InfluenceRadius(clipmap);
    Expected out;
    out.distance = influence;
    bool oneSided = false;
    bool twoSided = false;
    for (const uint32 candidate : candidates_) {
        const Object& object = objects_[candidate];
        if (GapToBox(position, object.bounds) >= influence) {
            continue;
        }

        const Span<const ShaderFloat4> row(
            rows_.Data() + usize{object.row} * render::DistanceFieldObjectFloat4Count,
            render::DistanceFieldObjectFloat4Count);
        const double surface = render::DistanceToObjectSurface(
            row, meshes_[object.mesh]->Views(), object.resident, position, influence);
        out.distance = math::Min(out.distance, surface);
        out.tolerance = math::Max(out.tolerance, object.tolerance);
        out.looseTolerance = math::Max(out.looseTolerance, object.mipTolerance);
        if (math::Abs(surface) < influence) {
            twoSided = twoSided || object.twoSided;
            oneSided = oneSided || !object.twoSided;
        }

        // 깊은 안쪽은 층마다 달리 센다.
        const double margin = object.tolerance + influence * EncodedStep;
        out.coverageAmbiguous = out.coverageAmbiguous ||
                                math::Abs(math::Abs(surface) - influence) < margin ||
                                surface <= -influence;
    }

    TerrainHit hits[MaxTerrainBatches];
    const uint32 hitCount = HitTerrains(clipmap, position, influence, false, hits);
    for (uint32 index = 0; index < hitCount; ++index) {
        const TerrainHit& hit = hits[index];
        out.torn = out.torn || hit.torn;
        if (hit.found) {
            const double tolerance = layout_.VoxelSize(clipmap) * 2.0e-3;
            const double margin = tolerance + influence * EncodedStep;
            out.distance = math::Min(out.distance, hit.distance);
            out.tolerance = math::Max(out.tolerance, tolerance);
            // 지형은 꽉 찬 표면이다.
            oneSided = oneSided || math::Abs(hit.distance) < influence;
            out.coverageAmbiguous = out.coverageAmbiguous ||
                                    math::Abs(math::Abs(hit.distance) - influence) < margin ||
                                    hit.distance <= -influence;
        }
    }

    out.distance = math::Max(out.distance, -influence);
    out.partlyCovered = twoSided && !oneSided;
    return out;
}

void GlobalDistanceFieldComparer::ComparePage(uint32 clipmap, uint32 layer, const uint32 (&page)[3],
                                              uint32 entry, bool hasResting,
                                              Counts& counts) noexcept {
    constexpr uint32 Size = render::GlobalDistanceFieldPageSize;
    constexpr uint32 CoverageSize = render::GlobalDistanceFieldCoveragePageSize;
    const double influence = layout_.InfluenceRadius(clipmap);
    const double pageSize = layout_.PageSize(clipmap);
    const double voxelSize = layout_.VoxelSize(clipmap);
    const Vec3d corner = placed_[clipmap].center - Vec3d::Splat(layout_.Extent(clipmap)) +
                         Vec3d(page[0], page[1], page[2]) * pageSize;
    const bool allocated = entry != render::GlobalDistanceFieldNoPage;
    if (!CollectCandidates(clipmap, layer, corner + Vec3d::Splat(0.5 * pageSize), 0.5 * pageSize)) {
        ++counts.wrong;
        return;
    }

    if (candidates_.IsEmpty() && pageTerrains_.IsEmpty()) {
        counts.unneeded += allocated ? 1u : 0u;
        return;
    }

    // 움직이는 층의 page는 움직이지 않는 page 위에 놓인다.
    if (allocated && layer == render::GlobalDistanceFieldLayerMoving && hasResting &&
        !CollectCandidates(clipmap, render::GlobalDistanceFieldLayerAll,
                           corner + Vec3d::Splat(0.5 * pageSize), 0.5 * pageSize)) {
        ++counts.wrong;
        return;
    }

    const uint32 number = entry & render::GlobalDistanceFieldPageIndexMask;
    bool partlyCovered = false;
    for (uint32 index = 0; index < PageVoxels; ++index) {
        const uint32 voxel[3] = {index % Size, index / Size % Size, index / (Size * Size)};
        const uint32 texel[3] = {voxel[0] / 2, voxel[1] / 2, voxel[2] / 2};
        const bool even = ((voxel[0] | voxel[1] | voxel[2]) & 1u) == 0;
        uint8 coverage = 255;
        if (allocated && even) {
            coverage = coverageAtlas_[AtlasIndex(number, CoverageSize, texel)];
            partlyCovered = partlyCovered || coverage == 0;
        }

        if (!even && (index + number) % VoxelStride != 0) {
            continue;
        }

        const Expected expected =
            Evaluate(clipmap, corner + Vec3d(voxel[0], voxel[1], voxel[2]) * voxelSize);
        if (expected.torn) {
            continue;
        }

        // 부호화의 반 칸이고, 움직이는 층은 이미 부호화한 값을 읽어 한 번 더 줄인다.
        const double quantization =
            influence * EncodedStep *
                (layer == render::GlobalDistanceFieldLayerMoving ? 1.0 : 0.5) +
            influence * 1.0e-4;
        const double tolerance = quantization + expected.tolerance;
        if (!allocated) {
            const bool close =
                math::Abs(expected.distance) < influence - tolerance - expected.looseTolerance;
            counts.missing += close ? 1u : 0u;
            continue;
        }

        const double encoded =
            static_cast<double>(pageAtlas_[AtlasIndex(number, Size, voxel)]) / 255.0;
        const double error = math::Abs((encoded * 2.0 - 1.0) * influence - expected.distance);
        ++counts.voxels;
        counts.worst = math::Max(counts.worst, error / influence);
        counts.loose += error > tolerance ? 1u : 0u;
        counts.wrong += error > tolerance + expected.looseTolerance ? 1u : 0u;
        if (even && !expected.coverageAmbiguous) {
            ++counts.coverageTexels;
            counts.wrongCoverage += (coverage == 0) == expected.partlyCovered ? 0u : 1u;
        }
    }

    if (allocated) {
        const bool marked = (entry & render::GlobalDistanceFieldPageCoverageBit) != 0;
        // 메시를 합칠 때 적은 bit는 지형이 coverage를 채워도 남는다.
        bool filled = false;
        for (const uint32 index : pageTerrains_) {
            filled = filled || (marked && terrains_[index].inDistanceField);
        }

        counts.wrongCoverageBits += marked == partlyCovered || filled ? 0u : 1u;
    }

    if (allocated && layout_.objectGrid) {
        CompareObjectCells(clipmap, corner, number, counts);
    }
}

void GlobalDistanceFieldComparer::CompareObjectCells(uint32 clipmap, const Vec3d& corner,
                                                     uint32 number, Counts& counts) noexcept {
    constexpr uint32 Side = render::GlobalDistanceFieldObjectCellsPerAxis;
    const double cellSize = layout_.PageSize(clipmap) / Side;
    for (uint32 cell = 0; cell < render::GlobalDistanceFieldObjectCells; ++cell) {
        const Vec3d position = corner + Vec3d(cell % Side + 0.5, cell / Side % Side + 0.5,
                                              cell / (Side * Side) + 0.5) *
                                            cellSize;
        const usize first = (usize{number} * render::GlobalDistanceFieldObjectCells + cell) *
                            render::GlobalDistanceFieldObjectsPerCell;
        const uint32 entries[render::GlobalDistanceFieldObjectsPerCell] = {
            pageObjects_[first], pageObjects_[first + 1], pageObjects_[first + 2],
            pageObjects_[first + 3]};
        ++counts.objectCells;
        counts.wrongObjectCells += ObjectCellMatches(clipmap, position, entries, counts) ? 0u : 1u;
    }
}

bool GlobalDistanceFieldComparer::ObjectCellMatches(uint32 clipmap, const Vec3d& position,
                                                    const uint32 (&entries)[4],
                                                    Counts& counts) const noexcept {
    const double cellExtent =
        0.5 * layout_.PageSize(clipmap) / render::GlobalDistanceFieldObjectCellsPerAxis;
    const double range =
        0.5 * layout_.VoxelSize(clipmap) * render::GlobalDistanceFieldObjectRangeHalfVoxels;
    const double farthest = math::Sqrt(3.0) * cellExtent + range;
    const double closest = -0.25 * cellExtent;
    const double step = (farthest - closest) / 255.0;
    uint32 listed = 0;
    while (listed < 4 && entries[listed] != render::GlobalDistanceFieldNoObject) {
        ++listed;
    }

    // 작은 것부터이고 빈 자리는 뒤에 있다.
    bool matches = true;
    for (uint32 index = 1; index < 4; ++index) {
        matches = matches && entries[index - 1] <= entries[index];
    }

    const double last =
        listed == 4
            ? closest + step * (entries[3] >> render::GlobalDistanceFieldObjectDistanceShift)
            : farthest;
    uint32 known = 0;
    const auto findListed = [&](uint32 sceneRow, double& stored) noexcept {
        bool found = false;
        for (uint32 index = 0; index < listed; ++index) {
            if ((entries[index] & render::GlobalDistanceFieldObjectRowMask) == sceneRow) {
                stored = closest +
                         step * (entries[index] >> render::GlobalDistanceFieldObjectDistanceShift);
                found = true;
            }
        }

        return found;
    };
    for (const uint32 candidate : candidates_) {
        const Object& object = objects_[candidate];
        const Box<double> grown = object.bounds.ExpandedBy(Vec3d::Splat(cellExtent));
        const Span<const ShaderFloat4> row(
            rows_.Data() + usize{object.row} * render::DistanceFieldObjectFloat4Count,
            render::DistanceFieldObjectFloat4Count);
        const double surface = render::DistanceToObjectSurface(row, meshes_[object.mesh]->Views(),
                                                               object.resident, position, farthest);
        const double tolerance = step + object.tolerance + object.mipTolerance;
        const double gap = GapToBox(position, grown);
        double stored = 0.0;
        if (findListed(object.sceneRow, stored)) {
            ++known;
            // 깊은 안쪽은 가장 작은 값에 모인다.
            matches = matches && gap <= range * 1.001 &&
                      math::Abs(stored - math::Max(surface, closest)) <= tolerance;
        } else {
            // 빠진 객체는 멀거나, 적힌 넷보다 가깝지 않다.
            const bool skipped = gap >= range * 0.999 ||
                                 math::Abs(surface) >= farthest - tolerance ||
                                 surface >= last - tolerance;
            matches = matches && skipped;
        }
    }

    TerrainHit hits[MaxTerrainBatches];
    const uint32 hitCount = HitTerrains(clipmap, position, farthest, true, hits);
    for (uint32 index = 0; index < hitCount; ++index) {
        const TerrainHit& hit = hits[index];
        if (hit.torn) {
            return true;
        }

        const double tolerance = step + layout_.VoxelSize(clipmap) * 2.0e-3;
        double stored = 0.0;
        if (hit.found && findListed(hit.sceneRow, stored)) {
            ++known;
            matches = matches && math::Abs(stored - math::Max(hit.distance, closest)) <= tolerance;
        } else if (hit.found) {
            matches = matches && (math::Abs(hit.distance) >= farthest - tolerance ||
                                  hit.distance >= last - tolerance);
        }
    }

    counts.listedObjects += listed;
    return matches && known == listed;
}

uint32 GlobalDistanceFieldComparer::Compare(const char* step, uint32 clipmapCount) noexcept {
    uint32 failures = 0;
    const auto check = [&](bool condition, const char* what) noexcept {
        if (!condition) {
            ++failures;
            printf("  [FAIL] global distance field, %s: %s\n", step, what);
        }
    };
    const uint32 pages = layout_.pagesPerAxis;
    const usize clipmapWords = layout_.PagesPerClipmap();
    const usize tableWords = clipmapWords * layout_.clipmapCount;
    const bool layered = layout_.layers > 1;
    for (uint32 clipmap = 0; clipmap < math::Min(clipmapCount, layout_.clipmapCount); ++clipmap) {
        Counts counts;
        if (!PackTerrains(clipmap)) {
            check(false, "the terrain rows are packed");
            break;
        }

        for (uint32 index = 0; index < clipmapWords; ++index) {
            const uint32 page[3] = {index % pages, index / pages % pages, index / (pages * pages)};
            const usize slot = clipmap * clipmapWords +
                               render::GlobalDistanceFieldPageSlot(layout_, placed_[clipmap], page);
            const uint32 first = pageTable_[slot];
            if (!layered) {
                ComparePage(clipmap, render::GlobalDistanceFieldLayerAll, page, first, false,
                            counts);
                continue;
            }

            const uint32 moving = pageTable_[tableWords + slot];
            const uint32 read = pageTable_[tableWords * 2 + slot];
            const uint32 chosen = moving != render::GlobalDistanceFieldNoPage ? moving : first;
            counts.wrongTable += read == chosen ? 0u : 1u;
            ComparePage(clipmap, render::GlobalDistanceFieldLayerStatic, page, first, false,
                        counts);
            ComparePage(clipmap, render::GlobalDistanceFieldLayerMoving, page, moving,
                        first != render::GlobalDistanceFieldNoPage, counts);
        }

        const uint32 wrongMips = CountWrongMips(clipmap);
        const uint32 mipTexels =
            layout_.mipResolution * layout_.mipResolution * layout_.mipResolution;
        const uint32 before = failures;
        check(counts.wrong == 0 && counts.loose * 50 <= counts.voxels,
              "page voxels equal the nearest object distance");
        check(counts.missing == 0, "pages near a surface are allocated");
        check(counts.unneeded == 0, "pages far from every object are not allocated");
        check(counts.wrongCoverage * 100 <= counts.coverageTexels,
              "coverage marks only the places near two-sided meshes");
        check(counts.wrongCoverageBits == 0, "the page table marks partly covered pages");
        check(counts.wrongTable == 0, "the read table holds the moving page or the static page");
        check(counts.wrongObjectCells * 500 <= counts.objectCells,
              "page cells list their nearest objects");
        // 폭의 끝(1)인지 아닌지가 바이트 하나로 갈리는 texel이 있다.
        check(wrongMips * 100 <= mipTexels, "the mip equals the CPU propagation");
        if (failures != before) {
            printf("    clipmap %u: %u voxels, loose %u, wrong %u, worst %.4f of the influence, "
                   "missing %u, unneeded pages %u, coverage %u of %u, coverage bits %u, table %u, "
                   "mip %u of %u, object cells %u of %u with %u objects\n",
                   clipmap, counts.voxels, counts.loose, counts.wrong, counts.worst, counts.missing,
                   counts.unneeded, counts.wrongCoverage, counts.coverageTexels,
                   counts.wrongCoverageBits, counts.wrongTable, wrongMips, mipTexels,
                   counts.wrongObjectCells, counts.objectCells, counts.listedObjects);
        }
    }

    check(FreeListMatches(), "the free list holds exactly the unused pages");
    return failures;
}

double GlobalDistanceFieldComparer::MipSource(uint32 clipmap,
                                              const int64 (&texel)[3]) const noexcept {
    constexpr uint32 Unique = render::GlobalDistanceFieldUniquePageSize;
    uint32 page[3] = {};
    uint32 voxel[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const uint32 clamped = static_cast<uint32>(
            math::Clamp<int64>(texel[axis], 0, static_cast<int64>(layout_.mipResolution) - 1));
        // 배율이 짝수라 texel의 중심이 voxel 위에 놓인다.
        const uint32 position = clamped * layout_.mipFactor + layout_.mipFactor / 2;
        page[axis] = math::Min(position / Unique, layout_.pagesPerAxis - 1);
        voxel[axis] = position - page[axis] * Unique;
    }

    const usize table =
        (layout_.layers == 1 ? 0u : 2u) * usize{layout_.clipmapCount} * layout_.PagesPerClipmap();
    const uint32 entry =
        pageTable_[table + usize{clipmap} * layout_.PagesPerClipmap() +
                   render::GlobalDistanceFieldPageSlot(layout_, placed_[clipmap], page)];
    if (entry == render::GlobalDistanceFieldNoPage) {
        return 1.0;
    }

    const uint32 number = entry & render::GlobalDistanceFieldPageIndexMask;
    const uint8 encoded =
        pageAtlas_[AtlasIndex(number, render::GlobalDistanceFieldPageSize, voxel)];
    return encoded == 255 ? 1.0
                          : (static_cast<double>(encoded) / 255.0 - 0.5) / layout_.mipFactor + 0.5;
}

uint32 GlobalDistanceFieldComparer::CountWrongMips(uint32 clipmap) noexcept {
    const uint32 side = layout_.mipResolution;
    const usize count = usize{side} * side * side;
    if (!mipValues_[0].TryResize(count) || !mipValues_[1].TryResize(count)) {
        return static_cast<uint32>(count);
    }

    const int64 last = static_cast<int64>(side) - 1;
    for (uint32 step = 0; step < render::GlobalDistanceFieldMipSteps; ++step) {
        const Array<double>& source = mipValues_[(step + 1) % 2];
        Array<double>& target = mipValues_[step % 2];
        const auto load = [&](int64 x, int64 y, int64 z) noexcept {
            const int64 texel[3] = {math::Clamp<int64>(x, 0, last), math::Clamp<int64>(y, 0, last),
                                    math::Clamp<int64>(z, 0, last)};
            if (step == 0) {
                return MipSource(clipmap, texel);
            }

            return source[static_cast<usize>((texel[2] * side + texel[1]) * side + texel[0])];
        };
        for (usize index = 0; index < count; ++index) {
            const int64 x = static_cast<int64>(index % side);
            const int64 y = static_cast<int64>(index / side % side);
            const int64 z = static_cast<int64>(index / side / side);
            const double nearest[3] = {math::Min(load(x - 1, y, z), load(x + 1, y, z)),
                                       math::Min(load(x, y - 1, z), load(x, y + 1, z)),
                                       math::Min(load(x, y, z - 1), load(x, y, z + 1))};
            const double value = PropagateDistance(load(x, y, z), nearest);
            // 단계마다 R8 텍스처를 거친다.
            target[index] =
                platform::PlatformMath::Floor(math::Clamp(value, 0.0, 1.0) * 255.0 + 0.5) / 255.0;
        }
    }

    // 반올림의 경계가 갈리면 단계마다 한 칸까지 달라진다.
    constexpr double Tolerance = 2.5 / 255.0;
    const Array<double>& result = mipValues_[(render::GlobalDistanceFieldMipSteps + 1) % 2];
    uint32 wrong = 0;
    for (usize index = 0; index < count; ++index) {
        const double actual = static_cast<double>(mip_[clipmap * count + index]) / 255.0;
        wrong += math::Abs(actual - result[index]) <= Tolerance ? 0u : 1u;
    }

    return wrong;
}

uint32 GlobalDistanceFieldComparer::UsedPages() const noexcept {
    const usize owned = usize{layout_.layers} * layout_.clipmapCount * layout_.PagesPerClipmap();
    uint32 used = 0;
    for (usize index = 0; index < owned; ++index) {
        used += pageTable_[index] == render::GlobalDistanceFieldNoPage ? 0u : 1u;
    }

    return used;
}

bool GlobalDistanceFieldComparer::FreeListMatches() noexcept {
    const uint32 total = layout_.AtlasPages();
    Array<uint8> seen(pageTable_.GetAllocator());
    const uint32 available = freePages_[0];
    if (available > total || UsedPages() + available != total || !seen.TryResize(total)) {
        printf("    %u pages are used and %d are free of %u\n", UsedPages(),
               static_cast<int32>(available), total);
        return false;
    }

    for (uint8& mark : seen) {
        mark = 0;
    }

    const usize owned = usize{layout_.layers} * layout_.clipmapCount * layout_.PagesPerClipmap();
    const auto take = [&](uint32 number) noexcept {
        const bool first = number < total && seen[number] == 0;
        if (first) {
            seen[number] = 1;
        }

        return first;
    };
    bool matches = true;
    for (usize index = 0; index < owned; ++index) {
        const uint32 entry = pageTable_[index];
        if (entry != render::GlobalDistanceFieldNoPage) {
            matches = take(entry & render::GlobalDistanceFieldPageIndexMask) && matches;
        }
    }

    for (uint32 index = 0; index < available; ++index) {
        matches = take(freePages_[index + 1]) && matches;
    }

    return matches;
}

render::GlobalDistanceFieldData GlobalDistanceFieldComparer::Data() const noexcept {
    render::GlobalDistanceFieldData data;
    data.layout = layout_;
    data.clipmaps = Span<const render::GlobalDistanceFieldClipmap>(placed_, layout_.clipmapCount);
    const usize words = usize{layout_.clipmapCount} * layout_.PagesPerClipmap();
    data.pageTable = pageTable_.View().Slice(pageTable_.Size() - words, words);
    data.pageAtlas = pageAtlas_.View();
    data.coverageAtlas = coverageAtlas_.View();
    data.mip = mip_.View();
    return data;
}

} // namespace sandbox
