#include <Renderer/RuntimeVirtualTextureDraws.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

#include "RowInstances.h"

// 페이지마다 그릴 물체를 고른다(Docs/Design/VirtualTexture 6.2절, UE
// RuntimeVirtualTextureRender.cpp GatherMeshesToDraw).
namespace rocks::render {

namespace {

// 가상 텍스처에 그리는 행 하나다.
struct PaintedRow {
    uint32 row = 0;
    int32 priority = 0;
    // 볼륨 공간의 상자와 그 가운데, 경계 구의 지름이다.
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

// 덮는 순서다. 위에서 내려다보므로 높은 것이 나중이다. 자리까지 같은 것은 그림의 해시로 가른다. 행
// 번호는 화면의 LOD가 바뀌면 달라지므로, 그림까지 같아 순서가 보이지 않을 때만 본다.
bool IsBelow(const PaintedRow& left, const PaintedRow& right) noexcept {
    if (left.priority != right.priority) {
        return left.priority < right.priority;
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

// 원하는 LOD나 그보다 거친 것 가운데 가장 자세한 것이다. 없으면 가장 거친 것이다. 목록은 비어 있지
// 않다.
const VirtualTextureLod& ChooseLod(Span<const VirtualTextureLod> lods, int32 lodBias,
                                   double ratio) noexcept {
    const usize last = lods.Size() - 1;
    if (!(ratio > 0.0)) {
        return lods[last];
    }

    const int32 wanted = lodBias - FloorLog2(ratio);
    for (const VirtualTextureLod& lod : lods) {
        if (static_cast<int64>(lod.lod) >= wanted) {
            return lod;
        }
    }

    return lods[last];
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
            if (!scene.DrawsInVirtualTextures(row) || !UsesTexture(row)) {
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
            // 줄 세우는 비용이 크므로 그릴 것만 남긴다. 지형 하나에 놓인 물체는 십만 개가 넘을 수
            // 있고 한 프레임의 페이지는 몇 개다.
            if (!RuntimeVirtualTextureSpace::Overlaps(painted.box, everyArea) ||
                !TouchesAnyPage(painted.box)) {
                continue;
            }

            if (auto pushed = rows_.TryPushBack(painted); !pushed) {
                return pushed;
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

            const VirtualTexturePrimitive& primitive =
                *source_.scene.VirtualTextureRows().Find(painted.row);
            const double ratio = painted.diameter / halfWidth;
            if (IsCulled(primitive, ratio, layout.PaddedTileSize(), shape.maxLevel - page.level)) {
                continue;
            }

            if (auto added = AddRow(painted.row, area, primitive.lodBias, ratio); !added) {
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

    bool TouchesAnyPage(const Box<double>& box) const noexcept {
        for (const PageArea& area : areas_) {
            if (RuntimeVirtualTextureSpace::Overlaps(area.box, box)) {
                return true;
            }
        }

        return false;
    }

    bool UsesTexture(uint32 row) const noexcept {
        for (const RenderVirtualTextureId texture :
             source_.scene.VirtualTextureRows().Find(row)->Textures()) {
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
        // 이 가상 텍스처에 낼 값이 없는 머티리얼은 준비되기를 기다리지도, 엔진 기본 머티리얼로
        // 대신하지도 않는다. artifact가 없으면 무엇을 내는지 모른다.
        const RenderMaterial* const material = source_.materials.Find(own);
        if (material != nullptr && material->artifact != nullptr &&
            !RuntimeVirtualTexturePixelNeeded(material->traits, output_)) {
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
        if (!chosen.material->state.twoSided) {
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
