#include <Renderer/RuntimeVirtualTextureDraws.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/RenderTerrainVirtualTextures.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <Renderer/TerrainVirtualTexture.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

#include "RowInstances.h"

// 페이지마다 그릴 물체를 고른다(Docs/Design/VirtualTexture 6.2절, UE
// RuntimeVirtualTextureRender.cpp GatherMeshesToDraw).
namespace rocks::render {

namespace {

// 가상 텍스처에 그리는 행 하나다.
struct PaintedRow {
    // 장면의 행이다. isTerrain이면 지형 테이블의 행이다.
    uint32 row = 0;
    bool isTerrain = false;
    int32 priority = 0;
    // 볼륨 공간의 상자와 그 가운데, 경계 구의 지름이다. 지형의 가운데와 지름은 높이와 상관없다.
    Box<double> box;
    Vec3d center;
    double diameter = 0.0;
    // 그림을 정하는 값들의 해시다.
    uint64 stamp = 0;
};

// 페이지 하나가 그리는 범위다(볼륨 공간).
struct PageArea {
    // 볼륨에서 테두리보다 멀리 나간 곳은 뺀다. 거친 level에서 볼륨이 없는 자리다.
    Box<double> box;
    // 테두리까지 더한 폭의 절반이다.
    double halfWidth = 0.0;
};

// 덮는 순서다. 지형은 물체의 바탕이므로 먼저다. 위에서 내려다보므로 높은 것이 나중이다. 자리까지
// 같은 것은 그림의 해시로 가른다. 행 번호는 화면의 LOD가 바뀌면 달라지므로, 그림까지 같아 순서가
// 보이지 않을 때만 본다.
bool IsBelow(const PaintedRow& left, const PaintedRow& right) noexcept {
    if (left.priority != right.priority) {
        return left.priority < right.priority;
    }

    if (left.isTerrain != right.isTerrain) {
        return left.isTerrain;
    }

    const double leftKeys[] = {left.center.z, left.center.x, left.center.y};
    const double rightKeys[] = {right.center.z, right.center.x, right.center.y};
    for (usize index = 0; index < 3; ++index) {
        if (leftKeys[index] != rightKeys[index]) {
            return leftKeys[index] < rightKeys[index];
        }
    }

    return left.stamp != right.stamp ? left.stamp < right.stamp : left.row < right.row;
}

// floor(log2(value))다. value는 유한한 양수여야 한다. 정규 수보다 작으면 가장 작은 지수다.
int32 FloorLog2(double value) noexcept {
    constexpr uint32 MantissaBits = 52;
    constexpr uint64 ExponentMask = 0x7FF;
    constexpr int32 ExponentBias = 1023;
    const uint64 bits = platform::BitCast<uint64>(value);
    return static_cast<int32>(bits >> MantissaBits & ExponentMask) - ExponentBias;
}

// 페이지에서 물체가 차지하는 크기로 그릴지와 LOD를 정한다. ratio는 경계 구의 지름 ÷ 페이지 폭의
// 절반이다.
bool IsCulled(const VirtualTexturePrimitive& primitive, double ratio, uint32 tilePixels,
              uint32 levelsAbove) noexcept {
    if (primitive.minCoverage != 0) {
        return math::Floor(ratio * tilePixels) <
               static_cast<double>(uint32{1} << primitive.minCoverage);
    }

    return levelsAbove < primitive.cullMips;
}

// 페이지에서 차지하는 크기에 맞는 LOD다. 물체에 없는 번호일 수 있다. 크기가 없으면 가장 거친
// 것이다.
int64 WantedLod(int32 lodBias, double ratio) noexcept {
    return ratio > 0.0 ? int64{lodBias} - FloorLog2(ratio) : NumericLimits<int64>::Max();
}

// 원하는 LOD나 그보다 거친 것 가운데 가장 자세한 것이다. 없으면 가장 거친 것이다. 목록은 비어 있지
// 않다.
const VirtualTextureLod& ChooseLod(Span<const VirtualTextureLod> lods, int32 lodBias,
                                   double ratio) noexcept {
    const int64 wanted = WantedLod(lodBias, ratio);
    for (const VirtualTextureLod& lod : lods) {
        if (static_cast<int64>(lod.lod) >= wanted) {
            return lod;
        }
    }

    return lods[lods.Size() - 1];
}

// 페이지들의 묶음을 만든다.
class PageDrawBuilder {
public:
    PageDrawBuilder(const RuntimeVirtualTextureDrawSource& source,
                    const RuntimeVirtualTextureSurface& surface, usize maxIndices,
                    Allocator& scratch, RuntimeVirtualTextureDraws& out) noexcept
        : source_(source), surface_(surface), space_(surface.shape.localToWorld),
          output_(
              static_cast<uint32>(RuntimeVirtualTexturePassOutputOf(surface.shape.values.content))),
          maxIndices_(maxIndices), areas_(scratch), rows_(scratch), visible_(scratch), out_(out) {
    }

    // pages 가운데 하나라도 닿는 행을 모아 덮는 순서로 둔다.
    Result<void> Collect(Span<const VirtualTexturePage> pages) noexcept {
        if (auto reserved = areas_.TryReserve(pages.Size()); !reserved) {
            return reserved;
        }

        Box<double> everyArea = Box<double>::Empty();
        for (const VirtualTexturePage& page : pages) {
            const PageArea area = AreaOf(page);
            (void)areas_.TryPushBack(area);
            everyArea = everyArea.Union(area.box);
        }

        const RenderScene& scene = source_.scene;
        for (const uint32 row : scene.VirtualTextureRows().Rows()) {
            if (!scene.DrawsInVirtualTextures(row) ||
                !UsesTexture(scene.VirtualTextureRows(), row)) {
                continue;
            }

            const BoxSphereBounds<double>& bounds = scene.MeshBounds(row);
            PaintedRow painted;
            painted.row = row;
            painted.priority = scene.TranslucencySortPriority(row);
            painted.box = space_.ToLocal(bounds);
            painted.center = (painted.box.min + painted.box.max) * 0.5;
            painted.diameter = 2.0 * bounds.sphereRadius;
            painted.stamp = scene.VirtualTextureRows().PictureStamp(row);
            if (auto kept = KeepTouched(painted, everyArea); !kept) {
                return kept;
            }
        }

        const RenderTerrainTable& table = scene.Terrains();
        const RenderTerrainVirtualTextures& terrains = scene.TerrainVirtualTextures();
        for (const uint32 row : terrains.Rows().Rows()) {
            if (!terrains.Draws(row, table) || !UsesTexture(terrains.Rows(), row)) {
                continue;
            }

            const TerrainRenderDesc& desc = table.Desc(row);
            const double middle = desc.componentSizeQuads * 0.5;
            PaintedRow painted;
            painted.row = row;
            painted.isTerrain = true;
            painted.priority = desc.translucencySortPriority;
            painted.box = space_.ToLocal(desc.bounds);
            painted.center =
                space_.ToLocal(desc.localToWorld.TransformPoint(Vec3d(middle, middle, 0.0)));
            painted.diameter = TerrainVirtualTextureDiameter(desc);
            painted.stamp = terrains.Rows().PictureStamp(row);
            if (auto kept = KeepTouched(painted, everyArea); !kept) {
                return kept;
            }
        }

        rows_.Sort(IsBelow);
        return Result<void>::Success();
    }

    // page는 Collect에 넘긴 것의 index번째다.
    Result<void> AddPage(const VirtualTexturePage& page, usize index) noexcept {
        const RuntimeVirtualTextureShape& shape = surface_.shape;
        const VirtualTexturePoolLayout& layout = shape.layout.pool;
        const Box<double>& area = areas_[index].box;
        const double halfWidth = areas_[index].halfWidth;
        RuntimeVirtualTexturePageDraws draws;
        draws.firstBatch = static_cast<uint32>(out_.batches.Size());
        pageFirstBatch_ = draws.firstBatch;
        firstWait_ = out_.waits.Size();
        for (const PaintedRow& painted : rows_) {
            if (!(halfWidth > 0.0) || !RuntimeVirtualTextureSpace::Overlaps(area, painted.box)) {
                continue;
            }

            const RenderScene& scene = source_.scene;
            const VirtualTexturePrimitive& primitive =
                *(painted.isTerrain ? scene.TerrainVirtualTextures().Rows()
                                    : scene.VirtualTextureRows())
                     .Find(painted.row);
            const double ratio = painted.diameter / halfWidth;
            if (IsCulled(primitive, ratio, layout.PaddedTileSize(), shape.maxLevel - page.level)) {
                continue;
            }

            auto added = painted.isTerrain ? AddTerrain(painted.row, primitive.lodBias, ratio)
                                           : AddRow(painted.row, area, primitive.lodBias, ratio);
            if (!added) {
                return added;
            }
        }

        draws.batchCount = static_cast<uint32>(out_.batches.Size()) - draws.firstBatch;
        draws.firstWait = static_cast<uint32>(firstWait_);
        draws.waitCount = static_cast<uint32>(out_.waits.Size() - firstWait_);
        return out_.pages.TryPushBack(draws);
    }

private:
    PageArea AreaOf(const VirtualTexturePage& page) const noexcept {
        const RuntimeVirtualTextureShape& shape = surface_.shape;
        const Box<double> full = space_.PageBox(shape.tiles, shape.layout.pool, page);
        const double pageWidth = space_.size.x * (uint64{1} << page.level) / shape.tiles.x;
        const double pageHeight = space_.size.y * (uint64{1} << page.level) / shape.tiles.y;
        const Vec3d border((full.Size().x - pageWidth) * 0.5, (full.Size().y - pageHeight) * 0.5,
                           0.0);
        PageArea area;
        area.box = Box<double>(ComponentMax(full.min, border * -1.0),
                               ComponentMin(full.max, space_.size + border));
        area.halfWidth = full.Size().x * 0.5;
        return area;
    }

    // 페이지에 닿으면 rows_에 넣는다. 줄 세우는 비용이 크므로 그릴 것만 남긴다. 지형 하나에 놓인
    // 물체는 십만 개가 넘을 수 있고 한 프레임의 페이지는 몇 개다. everyArea는 페이지를 모두 감싼다.
    Result<void> KeepTouched(const PaintedRow& painted, const Box<double>& everyArea) noexcept {
        const bool touches = RuntimeVirtualTextureSpace::Overlaps(painted.box, everyArea) &&
                             TouchesAnyPage(painted.box);
        return touches ? rows_.TryPushBack(painted) : Result<void>::Success();
    }

    bool TouchesAnyPage(const Box<double>& box) const noexcept {
        for (const PageArea& area : areas_) {
            if (RuntimeVirtualTextureSpace::Overlaps(area.box, box)) {
                return true;
            }
        }

        return false;
    }

    bool UsesTexture(const VirtualTexturePrimitives& rows, uint32 row) const noexcept {
        for (const RenderVirtualTextureId texture : rows.Find(row)->Textures()) {
            if (texture == surface_.texture) {
                return true;
            }
        }

        return false;
    }

    Result<void> AddRow(uint32 row, const Box<double>& area, int32 lodBias, double ratio) noexcept {
        const RenderScene& scene = source_.scene;
        // GPU Scene의 버퍼가 느는 동안 새 행은 아직 그려지지 않는다. 행을 받아도 그림이 바뀐 것으로
        // 치지 않으므로 여기서 적어야 한다.
        if (!source_.gpuScene.HasAllRows(scene, row)) {
            if (auto waits = AddWait(RuntimeVirtualTextureWait{}); !waits) {
                return waits;
            }
        }

        if (auto selected = SelectInstances(row, area); !selected) {
            return selected;
        }

        const RowInstances drawn(scene, source_.gpuScene, &visible_, row, 0, false);
        if (!drawn.HasRows()) {
            return Result<void>::Success();
        }

        const VirtualTexturePrimitives& painted = scene.VirtualTextureRows();
        const Span<const VirtualTextureLod> lods = painted.Lods(row);
        if (lods.IsEmpty()) {
            const Span<const RenderMaterialId> materials = scene.SectionMaterials(row);
            const auto states = scene.SectionStates(row);
            for (usize section = 0; section < materials.Size(); ++section) {
                if (!states[section].IsDrawn()) {
                    continue;
                }

                if (auto added = AddSection(row, drawn, scene.Mesh(row), materials[section],
                                            static_cast<uint32>(section));
                    !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        }

        const VirtualTextureLod& lod = ChooseLod(lods, lodBias, ratio);
        const RenderMesh* const mesh = source_.meshes.Find(lod.mesh);
        const Span<const RenderMaterialId> materials = painted.LodMaterials(row, lod);
        for (usize section = 0; mesh != nullptr && section < materials.Size(); ++section) {
            if (mesh->sections[section].disabled) {
                continue;
            }

            if (auto added = AddSection(row, drawn, lod.mesh, materials[section],
                                        static_cast<uint32>(section));
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 지형 component 하나를 고정 격자 하나로 그린다(6.4절).
    Result<void> AddTerrain(uint32 row, int32 lodBias, double ratio) noexcept {
        const RenderTerrainTable& table = source_.scene.Terrains();
        const TerrainRenderDesc& desc = table.Desc(row);
        const uint32 materialLod = TerrainVirtualTextureMaterialLod(desc);
        const RenderMaterialId own = desc.materials[desc.lodToMaterial[materialLod]];
        if (PaintsNothing(own)) {
            return Result<void>::Success();
        }

        const TerrainMaterialPick pick = table.ChooseMaterial(row, materialLod, source_.materials);
        if (pick.outcome == TerrainMaterialOutcome::Wait ||
            pick.reason == RenderMaterialReason::Compiling) {
            return AddWait(RuntimeVirtualTextureWait::ForMaterial(own));
        }

        if (pick.outcome != TerrainMaterialOutcome::Draw ||
            !RuntimeVirtualTexturePixelNeeded(pick.material->traits, output_)) {
            return Result<void>::Success();
        }

        // 화면처럼 검은 heightmap으로 그리면 푹 꺼진 땅이 타일에 굳는다. 올리지 못한 것은 기다려도
        // 오지 않는다.
        const auto heightmap = source_.handles.State(RenderHandle{desc.heightmap.slot});
        if (!heightmap || heightmap.Value() != RenderResourceState::Ready) {
            return heightmap && heightmap.Value() == RenderResourceState::Pending
                       ? AddWait(RuntimeVirtualTextureWait::ForTexture(desc.heightmap))
                       : Result<void>::Success();
        }

        if (table.GpuRow(row) == NoTerrainGpuRow) {
            return AddWait(RuntimeVirtualTextureWait{});
        }

        const bool readsHeight = CanReadTerrainHeightPerPixel(desc, space_.axes[2]);
        const TerrainVirtualTextureLods lods = TerrainVirtualTextureLodsOf(desc, readsHeight);
        InstanceBatch batch;
        batch.pass = MeshPass::RuntimeVirtualTexture;
        batch.material = pick.id;
        batch.cull = graphics::CullMode::None;
        if (!pick.material->state.twoSided) {
            batch.cull = table.NegativeDeterminant(row) != space_.isMirrored
                             ? graphics::CullMode::Front
                             : graphics::CullMode::Back;
        }

        batch.count = 1;
        batch.terrainRow = row;
        batch.terrainLod = static_cast<uint32>(
            math::Clamp(WantedLod(lodBias, ratio), int64{lods.first}, int64{lods.last}));
        batch.terrainHeight =
            readsHeight ? desc.virtualTextureHeight : RenderTerrainVirtualTextureHeight::Mesh;
        return out_.batches.TryPushBack(batch);
    }

    // 이 가상 텍스처에 낼 값이 없는 머티리얼이다. 준비되기를 기다리지도, 엔진 기본 머티리얼로
    // 대신하지도 않는다. artifact가 없으면 무엇을 내는지 모른다.
    bool PaintsNothing(RenderMaterialId id) const noexcept {
        const RenderMaterial* const material = source_.materials.Find(id);
        return material != nullptr && material->artifact != nullptr &&
               !RuntimeVirtualTexturePixelNeeded(material->traits, output_);
    }

    // 인스턴스 묶음에서 페이지에 닿는 chunk만 남긴다.
    Result<void> SelectInstances(uint32 row, const Box<double>& area) noexcept {
        visible_.Clear();
        const RenderInstanceGroup* const group = source_.scene.InstanceGroup(row);
        if (group == nullptr) {
            return Result<void>::Success();
        }

        const Vec3d origin = source_.scene.LocalToWorld(row).GetTranslation();
        VisibleInstanceGroup selected;
        selected.row = row;
        for (uint32 chunk = 0; chunk < group->ChunkCount(); ++chunk) {
            const uint64 occupied = group->OccupiedMask(chunk);
            if (occupied == 0) {
                continue;
            }

            const InstanceChunk& box = group->Chunk(chunk);
            const Vec3d low = origin + Vec3d(box.relativeMin);
            const Vec3d high = origin + Vec3d(box.relativeMax);
            BoxSphereBounds<double> bounds;
            bounds.origin = (low + high) * 0.5;
            bounds.boxExtent = (high - low) * 0.5;
            if (!RuntimeVirtualTextureSpace::Overlaps(area, space_.ToLocal(bounds))) {
                continue;
            }

            if (auto pushed = visible_.chunks.TryPushBack(
                    VisibleInstanceChunk{chunk, selected.instanceCount});
                !pushed) {
                return pushed;
            }

            selected.instanceCount +=
                static_cast<uint32>(platform::PlatformMath::PopCount64(occupied));
        }

        selected.chunkCount = static_cast<uint32>(visible_.chunks.Size());
        return visible_.groups.TryPushBack(selected);
    }

    Result<void> AddSection(uint32 row, const RowInstances& drawn, RenderMeshId mesh,
                            RenderMaterialId own, uint32 section) noexcept {
        if (PaintsNothing(own)) {
            return Result<void>::Success();
        }

        // 화면은 컴파일하는 동안 엔진 기본 머티리얼로 그리지만 여기서는 그 무늬가 타일에 굳는다.
        const MeshSectionMaterial chosen = ChooseMeshSectionMaterial(source_.materials, own, false);
        if (chosen.choice == SectionMaterialChoice::Wait ||
            chosen.reason == RenderMaterialReason::Compiling) {
            return AddWait(RuntimeVirtualTextureWait::ForMaterial(own));
        }

        if (chosen.material == nullptr ||
            !RuntimeVirtualTexturePixelNeeded(chosen.material->traits, output_)) {
            return Result<void>::Success();
        }

        graphics::CullMode cull = graphics::CullMode::None;
        if (!chosen.material->state.twoSided && !source_.scene.DrawsBackFaces(row)) {
            cull = source_.scene.ObjectCull(row);
            cull = space_.isMirrored ? FlippedCull(cull) : cull;
        }

        const FacingParts parts = SplitFacing(drawn, cull);
        for (const FacingPart& part : parts.View()) {
            const uint32 count = math::Min(part.count, IndexRoom(out_.indices, maxIndices_));
            out_.undrawn += part.count - count;
            if (count != part.count) {
                if (auto waits = AddWait(RuntimeVirtualTextureWait{}); !waits) {
                    return waits;
                }
            }

            if (count == 0) {
                continue;
            }

            InstanceBatch batch;
            batch.pass = MeshPass::RuntimeVirtualTexture;
            batch.mesh = mesh;
            batch.cull = part.cull;
            batch.material = chosen.id;
            batch.section = section;
            batch.offset = static_cast<uint32>(out_.indices.Size());
            batch.count = count;
            batch.splineMesh = source_.scene.SplineMesh(row) != nullptr;
            if (!Extend(batch)) {
                if (auto pushed = out_.batches.TryPushBack(batch); !pushed) {
                    return pushed;
                }
            }

            if (auto appended = drawn.Append(part.facing, count, InstanceCandidateUnculledGroup,
                                             out_.indices, nullptr);
                !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    // 지금 만드는 페이지에서 빠진 것이다.
    Result<void> AddWait(const RuntimeVirtualTextureWait& wait) noexcept {
        return AddRuntimeVirtualTextureWait(out_.waits, firstWait_, wait);
    }

    // 바로 앞의 묶음과 같은 것을 그리면 그 묶음을 늘린다. 인스턴스는 목록 순서로 그려지므로 덮는
    // 순서가 그대로다.
    bool Extend(const InstanceBatch& batch) noexcept {
        if (out_.batches.Size() == pageFirstBatch_) {
            return false;
        }

        InstanceBatch& last = out_.batches[out_.batches.Size() - 1];
        if (last.mesh != batch.mesh || last.cull != batch.cull || last.material != batch.material ||
            last.section != batch.section || last.splineMesh != batch.splineMesh ||
            last.offset + last.count != batch.offset) {
            return false;
        }

        last.count += batch.count;
        return true;
    }

    const RuntimeVirtualTextureDrawSource& source_;
    const RuntimeVirtualTextureSurface& surface_;
    RuntimeVirtualTextureSpace space_;
    // RuntimeVirtualTexturePassOutput의 퍼뮤테이션 번호다.
    uint32 output_;
    usize maxIndices_;
    // Collect에 넘긴 페이지마다 하나다.
    Array<PageArea> areas_;
    // 덮는 순서다.
    Array<PaintedRow> rows_;
    // 지금 보는 묶음에서 그릴 chunk다.
    VisibleInstances visible_;
    uint32 pageFirstBatch_ = 0;
    usize firstWait_ = 0;
    RuntimeVirtualTextureDraws& out_;
};

} // namespace

Result<void> AppendRuntimeVirtualTextureDraws(const RuntimeVirtualTextureDrawSource& source,
                                              const RuntimeVirtualTextureSurface& surface,
                                              Span<const VirtualTexturePage> pages,
                                              usize maxIndices, Allocator& scratch,
                                              RuntimeVirtualTextureDraws& out) noexcept {
    if (pages.IsEmpty()) {
        return Result<void>::Success();
    }

    PageDrawBuilder builder(source, surface, maxIndices, scratch, out);
    if (auto collected = builder.Collect(pages); !collected) {
        return collected;
    }

    for (usize index = 0; index < pages.Size(); ++index) {
        if (auto added = builder.AddPage(pages[index], index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
