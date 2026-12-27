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
    // 볼륨 공간의 상자와 경계 구의 지름이다.
    Box<double> box;
    double diameter = 0.0;

    Vec3d Center() const noexcept {
        return (box.min + box.max) * 0.5;
    }
};

// 덮는 순서다. 위에서 내려다보므로 높은 것이 나중이다. 행 번호는 LOD가 바뀌면 달라져 마지막에 본다.
bool IsBelow(const PaintedRow& left, const PaintedRow& right) noexcept {
    if (left.priority != right.priority) {
        return left.priority < right.priority;
    }

    const Vec3d leftCenter = left.Center();
    const Vec3d rightCenter = right.Center();
    const double leftKeys[] = {leftCenter.z, leftCenter.x, leftCenter.y};
    const double rightKeys[] = {rightCenter.z, rightCenter.x, rightCenter.y};
    for (usize index = 0; index < 3; ++index) {
        if (leftKeys[index] != rightKeys[index]) {
            return leftKeys[index] < rightKeys[index];
        }
    }

    return left.row < right.row;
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
          maxIndices_(maxIndices), rows_(scratch), visible_(scratch), out_(out) {
    }

    Result<void> CollectRows() noexcept {
        const RenderScene& scene = source_.scene;
        const Box<double> volume(Vec3d::Zero(), space_.size);
        for (const uint32 row : scene.VirtualTextureRows().Rows()) {
            if (!scene.DrawsInVirtualTextures(row) || !UsesTexture(row)) {
                continue;
            }

            const BoxSphereBounds<double>& bounds = scene.MeshBounds(row);
            PaintedRow painted;
            painted.row = row;
            painted.priority = scene.TranslucencySortPriority(row);
            painted.box = space_.ToLocal(bounds);
            painted.diameter = 2.0 * bounds.sphereRadius;
            if (!RuntimeVirtualTextureSpace::Overlaps(painted.box, volume)) {
                continue;
            }

            if (auto pushed = rows_.TryPushBack(painted); !pushed) {
                return pushed;
            }
        }

        rows_.Sort(IsBelow);
        return Result<void>::Success();
    }

    Result<void> AddPage(const VirtualTexturePage& page) noexcept {
        const RuntimeVirtualTextureShape& shape = surface_.shape;
        const VirtualTexturePoolLayout& layout = shape.layout.pool;
        const Box<double> area = space_.PageBox(shape.tiles, layout, page);
        const double halfWidth = (area.max.x - area.min.x) * 0.5;
        RuntimeVirtualTexturePageDraws draws;
        draws.firstBatch = static_cast<uint32>(out_.batches.Size());
        pageFirstBatch_ = draws.firstBatch;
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
        return out_.pages.TryPushBack(draws);
    }

private:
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
        const MeshSectionMaterial chosen = ChooseMeshSectionMaterial(source_.materials, own, false);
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
    // 덮는 순서다.
    Array<PaintedRow> rows_;
    // 지금 보는 묶음에서 그릴 chunk다.
    VisibleInstances visible_;
    uint32 pageFirstBatch_ = 0;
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
    if (auto collected = builder.CollectRows(); !collected) {
        return collected;
    }

    for (const VirtualTexturePage& page : pages) {
        if (auto added = builder.AddPage(page); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
