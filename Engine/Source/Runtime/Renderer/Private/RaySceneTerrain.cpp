#include <Renderer/RaySceneTerrain.h>

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/AccelerationStructure.h>
#include <Platform/Memory.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RaySceneCulling.h>
#include <Renderer/RaySceneRecords.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/VirtualTexturePrimitives.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "RaySceneSections.h"

namespace rocks::render {

namespace {

// 칸의 LOD다. 정점 셰이더의 TerrainSectionLod와 같은 식이다.
float SectionLodOf(const TerrainRenderDesc& desc, float cell, uint32 bias) noexcept {
    return math::Min(cell + static_cast<float>(bias), static_cast<float>(desc.lastLodIndex));
}

uint32 FlagsOf(const TerrainRenderDesc& desc) noexcept {
    return (desc.visibleInMainPass ? RenderInstanceVisible : 0u) |
           (desc.castShadow ? RenderInstanceCastShadow : 0u) |
           (desc.affectDynamicIndirectLighting ? 0u : RenderInstanceNoDynamicIndirect);
}

} // namespace

uint64 RayTerrainShapeStamp(const RenderTerrainTable& table, uint32 row, Span<const float> lods,
                            const TerrainMaterialPick& pick,
                            const RaySceneSettings& settings) noexcept {
    const TerrainRenderDesc& desc = table.Desc(row);
    const uint32 cell = table.LodCell(row);
    const float center = SectionLodOf(desc, lods[cell], settings.terrainLodBias);
    const bool moves = pick.material->traits.usesWpo;
    if (moves && static_cast<int32>(center) <= settings.terrainWpoLastLod) {
        return 0;
    }

    uint64 hash = HashCombine(table.Revision(row), desc.heightmapRevision);
    hash = HashCombine(hash, platform::BitCast<uint32>(center));
    // 경계는 이웃이 더 거칠 때만 달라진다(TerrainCalcLod). 격자 밖의 이웃은 자기 자신이다.
    const TerrainLodGroup& group = table.LodGroups()[table.LodGroupOf(row)];
    const IntVec2 local(desc.gridCoord.x - group.min.x, desc.gridCoord.y - group.min.y);
    constexpr int32 Offsets[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (const int32(&offset)[2] : Offsets) {
        const int32 x = math::Clamp(local.x + offset[0], 0, group.size.x - 1);
        const int32 y = math::Clamp(local.y + offset[1], 0, group.size.y - 1);
        const uint32 neighbor = group.offset + static_cast<uint32>(y * group.size.x + x);
        const float edge =
            math::Max(center, SectionLodOf(desc, lods[neighbor], settings.terrainLodBias));
        hash = HashCombine(hash, platform::BitCast<uint32>(edge));
    }

    if (moves) {
        hash = HashCombine(hash, (uint64{pick.id.slot.generation} << 32) | pick.id.slot.index);
        hash = HashCombine(hash, table.MaterialRevision(*pick.material, pick.material->revision));
        hash = HashCombine(hash, table.CustomPrimitiveDataHash(row));
    }

    return hash != 0 ? hash : 1;
}

RaySceneTerrain::RaySceneTerrain(Allocator& allocator) noexcept
    : allocator_(&allocator), views_(allocator) {
}

void RaySceneTerrain::BeginUpdate(const RenderTerrainTable& table,
                                  Span<const RaySceneViewDesc> views, RaySceneRecords& records,
                                  uint64 frame) noexcept {
    for (usize index = views_.Size(); index-- > 0;) {
        View& entry = views_[index];
        for (const RaySceneViewDesc& view : views) {
            if (view.view == entry.view && !view.terrainLods.IsEmpty()) {
                entry.tracedFrame = frame;
            }
        }

        const bool kept = frame <= entry.tracedFrame + RayGeometryKeepFrames;
        for (uint32 row = 0; row < entry.rows.Size(); ++row) {
            if (!kept || !table.IsRowAlive(row)) {
                records.Free(entry.rows[row].record);
                entry.rows[row] = Row{};
            }
        }

        if (!kept) {
            (void)views_.TryRemoveAt(index);
        }
    }
}

Result<RaySceneTerrain::View*> RaySceneTerrain::FindOrCreate(ViewId view, uint32 rowCount,
                                                             uint64 frame) noexcept {
    using Out = Result<View*>;
    View* found = nullptr;
    for (View& entry : views_) {
        found = entry.view == view ? &entry : found;
    }

    if (found == nullptr) {
        View made(*allocator_);
        made.view = view;
        made.tracedFrame = frame;
        if (auto pushed = views_.TryPushBack(Move(made)); !pushed) {
            return Out::Failure(pushed.Error());
        }

        found = &views_.Last();
    }

    if (found->rows.Size() < rowCount) {
        if (auto sized = found->rows.TryResize(rowCount); !sized) {
            return Out::Failure(sized.Error());
        }
    }

    return Out::Success(found);
}

// 마스크 component의 테이블을 요청하고 기록을 목록에 넣는다(8.2.5절). 껐거나 테이블이 필요 없는
// 머티리얼도 목록에 넣어 기록의 옛 자리를 지운다.
Result<void> RaySceneTerrain::RequestOpacity(const Input& input, const RayOpacityKey& key,
                                             const TerrainMaterialPick& pick, Row& entry) noexcept {
    if (input.settings.opacity && RayOpacityNeeded(pick.material->traits)) {
        const RayGeometry& geometry = input.geometries.Slot(entry.geometry.slot);
        RayOpacityRequest request;
        request.triangleCount = geometry.triangleCount;
        request.gpuRow = geometry.gpuRow;
        request.terrain = geometry.terrain;
        request.stamp = geometry.shape;
        if (auto requested = input.opacity.Request(entry.opacity, key, request); !requested) {
            return requested;
        }
    } else {
        entry.opacity = RayOpacityRef{};
    }

    return input.maskedRecords.TryPushBack({entry.record.first, entry.opacity});
}

Result<void> RaySceneTerrain::AddView(const Input& input, const RaySceneViewDesc& view,
                                      const RayCullingView& culling,
                                      Array<RayInstanceCandidate>& candidates, uint32& culled,
                                      uint32& sectionFlags) noexcept {
    const RenderTerrainTable& table = input.table;
    if (!input.settings.terrain || view.terrainLods.IsEmpty()) {
        return Result<void>::Success();
    }

    auto state = FindOrCreate(view.view, table.RowCount(), input.frame);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    for (uint32 row = 0; row < table.RowCount(); ++row) {
        const uint32 cell = table.LodCell(row);
        if (!table.IsRowAlive(row) || cell >= view.terrainLods.Size() ||
            table.GpuRow(row) > graphics::MaxRayInstanceValue) {
            continue;
        }

        const TerrainRenderDesc& desc = table.Desc(row);
        const uint32 rowFlags = FlagsOf(desc);
        if ((!desc.visibleInMainPass && !desc.castShadow) || !desc.visibleInRayTracing) {
            continue;
        }

        if (IsRayInstanceCulled(culling, desc.bounds,
                                DrawDistanceRange{0.0, desc.maxDrawDistance})) {
            ++culled;
            continue;
        }

        const uint32 lod = TerrainDrawLod(
            desc, view.terrainLods[cell] + static_cast<float>(input.settings.terrainLodBias));
        const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, input.materials);
        if (pick.outcome != TerrainMaterialOutcome::Draw) {
            continue;
        }

        const uint32 flags = RayGeometryFlagsOf(pick.material, view.pathTraced) |
                             (desc.receivesDecals ? 0u : RayGeometryNoDecals) |
                             (desc.holdout ? RayGeometryHoldout : 0u);
        RayInstanceTraits traits;
        uint32 firstFlags = 0;
        AddRaySection(flags, rowFlags, true, firstFlags, traits);
        // 다른 view가 보이라고 해서 장면에 남은 component다. 메시와 같이 화면에서 나간 광선에만
        // 보이지 않는다(RaySceneInstances).
        if (!view.showVirtualTexturePrimitives && input.virtualTextureRows.HidesPerView(row)) {
            traits.mask &= ~uint32{RayMaskCamera};
        }

        if (traits.mask == 0) {
            continue;
        }

        RayTerrainGeometry shape;
        shape.sideVertices = (desc.subsectionSizeQuads + 1) >> lod;
        shape.subsections = desc.numSubsections;
        shape.lodBias = input.settings.terrainLodBias;
        shape.lodBlock = view.terrainLodBlock;
        shape.material = pick.id;
        Row& entry = state.Value()->rows[row];
        auto slot = input.geometries.RequestTerrain(
            entry.geometry, shape, row, table.GpuRow(row),
            RayTerrainShapeStamp(table, row, view.terrainLods, pick, input.settings), input.frame);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        if (slot.Value() == NoRayGeometry ||
            input.geometries.Slot(slot.Value()).state == RayGeometryState::Unusable) {
            continue;
        }

        uint32 hitBin = NoRayHitBin;
        if (input.hitBins != nullptr && RayHitSurfaceNeeded(pick.material->traits)) {
            RayHitBinKey key;
            key.material = pick.id;
            key.scene = input.scene;
            key.row = row;
            key.view = view.view;
            if (auto requested = input.hitBins->Request(entry.hitBin, key, shape); !requested) {
                return requested;
            }

            hitBin = input.hitBins->NumberOf(entry.hitBin);
        }

        const shader::ShaderUint4 value{input.geometries.Slot(slot.Value()).firstTriangle,
                                        RayGeometryValueOf(flags, hitBin), 0u, 0u};
        const bool fresh = entry.record.count == 0;
        auto held = input.records.Resize(entry.record, 1);
        if (!held) {
            return Result<void>::Failure(held.Error());
        }

        if (!held.Value()) {
            continue;
        }

        if (fresh || entry.value.x != value.x || entry.value.y != value.y) {
            input.records.Set(entry.record.first, value);
            entry.value = value;
        }

        if ((flags & RayGeometryMasked) != 0) {
            RayOpacityKey key;
            key.material = pick.id;
            key.scene = input.scene;
            key.row = row;
            key.view = view.view;
            if (auto requested = RequestOpacity(input, key, pick, entry); !requested) {
                return requested;
            }
        }

        sectionFlags |= flags;
        graphics::RayInstance instance;
        instance.SetId(table.GpuRow(row), static_cast<uint8>(traits.mask));
        instance.SetHitGroup(entry.record.first, RayInstanceFlagsOf(traits));
        const RayInstanceCandidate candidate{slot.Value(), instance.idAndMask,
                                             instance.hitGroupOffsetAndFlags};
        if (auto pushed = candidates.TryPushBack(candidate); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
