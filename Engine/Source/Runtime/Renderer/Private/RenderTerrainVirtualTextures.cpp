#include <Renderer/RenderTerrainVirtualTextures.h>

#include <Base/InitializerList.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/RenderVirtualTextureVolumeTable.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/TerrainVirtualTexture.h>

// 런타임 가상 텍스처에 그리는 지형의 표다(Docs/Design/VirtualTexture 8.2절과 8.3절).
namespace rocks::render {

namespace {

uint64 HashDouble(uint64 hash, double value) noexcept {
    return HashCombine(hash, platform::BitCast<uint64>(value));
}

uint64 HashVec4(uint64 hash, const Vec4& value) noexcept {
    for (const float element : {value.x, value.y, value.z, value.w}) {
        hash = HashCombine(hash, platform::BitCast<uint32>(element));
    }

    return hash;
}

uint64 HashIntVec2(uint64 hash, const IntVec2& value) noexcept {
    return HashCombine(hash, (static_cast<uint64>(static_cast<uint32>(value.x)) << 32) |
                                 static_cast<uint32>(value.y));
}

VirtualTexturePrimitiveDesc PrimitiveDescOf(const RenderTerrainTable& table, uint32 row) noexcept {
    const TerrainRenderDesc& desc = table.Desc(row);
    VirtualTexturePrimitiveDesc value;
    value.virtualTexture = desc.virtualTexture;
    value.flags = table.SentFlags(row) | desc.editorFlags;
    value.maxDrawDistance = desc.maxDrawDistance;
    value.canDraw = true;
    // 높이와 weight의 내용은 stamp에 없다.
    value.comparable = false;
    return value;
}

// 그림을 정하는 값들의 해시다. bounds와 heightmap의 내용은 넣지 않는다. 높이를 고치면 둘 다 바뀌어
// 붓이 닿은 자리만 다시 그리는 뜻이 없어진다.
uint64 StampOf(const RenderTerrainTable& table, uint32 row,
               const RenderMaterialTable& materials) noexcept {
    const TerrainRenderDesc& desc = table.Desc(row);
    const RenderPrimitiveVirtualTextureDesc& texture = desc.virtualTexture;
    // 페이지마다 그릴지와 LOD, 순서를 정하는 값이다.
    uint64 stamp = HashCombine(
        (uint64{static_cast<uint8>(texture.lodBias)} << 32) | (uint64{texture.cullMips} << 24) |
            (uint64{texture.minCoverage} << 16) | (uint64{desc.virtualTextureNumLods} << 8) |
            static_cast<uint64>(desc.virtualTextureHeight),
        static_cast<uint32>(desc.translucencySortPriority));
    stamp = HashIntVec2(stamp, IntVec2(desc.lastLodIndex, desc.forcedLod));
    stamp = HashCombine(stamp, static_cast<uint32>(desc.lodBias));

    for (const double value : desc.localToWorld.m) {
        stamp = HashDouble(stamp, value);
    }

    // 머티리얼이 Actor의 위치와 layer UV를 읽을 수 있다.
    const Vec3d& actor = desc.actorWorldPosition;
    stamp = HashDouble(HashDouble(HashDouble(stamp, actor.x), actor.y), actor.z);
    stamp = HashIntVec2(stamp, desc.sectionBase);
    stamp = HashCombine(stamp, (uint64{desc.subsectionSizeQuads} << 8) | desc.numSubsections);

    const SlotHandle heightmap = desc.heightmap.slot;
    stamp = HashCombine(stamp, HashCombine(heightmap.index, heightmap.generation));
    stamp = HashVec4(HashIntVec2(stamp, desc.heightmapSize), desc.heightmapScaleBias);
    const Vec2& subsection = desc.weightmapSubsectionOffset;
    stamp = HashVec4(HashVec4(stamp, desc.weightmapScaleBias),
                     Vec4(subsection.x, subsection.y, 0.0f, 0.0f));

    const TerrainMaterialPick pick =
        table.ChooseMaterial(row, TerrainVirtualTextureMaterialLod(desc), materials);
    stamp = HashCombine(stamp, (static_cast<uint64>(pick.outcome) << 8) |
                                   static_cast<uint64>(pick.reason));
    stamp = HashCombine(stamp, HashCombine(pick.id.slot.index, pick.id.slot.generation));
    stamp = HashCombine(stamp, table.CustomPrimitiveDataHash(row));
    if (pick.material != nullptr) {
        stamp = HashCombine(stamp, pick.material->structureRevision);
        stamp = HashCombine(stamp, pick.material->lateTextureRevision);
    }

    return stamp;
}

// 그리는 볼륨 모두에서 높이를 픽셀에서 읽는가다. 볼륨이 바뀌면 그 가상 텍스처를 모두 다시 그리므로
// 지금의 볼륨만 본다.
bool ReadsHeightPerPixel(const TerrainRenderDesc& desc,
                         const RenderVirtualTextureVolumeTable& volumes) noexcept {
    bool reads = desc.virtualTextureHeight != RenderTerrainVirtualTextureHeight::Mesh;
    for (const RenderVirtualTextureId texture : desc.virtualTexture.textures) {
        const RenderVirtualTextureVolumeDesc* const volume = volumes.FindDrawable(texture);
        if (reads && volume != nullptr) {
            reads = CanReadTerrainHeightPerPixel(
                desc, RuntimeVirtualTextureSpace(volume->localToWorld).axes[2]);
        }
    }

    return reads;
}

void AddEdit(RenderTerrainVirtualTextureEdit& edit,
             const RenderTerrainVirtualTextureEdit& added) noexcept {
    if (added.IsEmpty()) {
        return;
    }

    if (edit.IsEmpty()) {
        edit = added;
        return;
    }

    edit.min = IntVec2(math::Min(edit.min.x, added.min.x), math::Min(edit.min.y, added.min.y));
    edit.max = IntVec2(math::Max(edit.max.x, added.max.x), math::Max(edit.max.y, added.max.y));
    edit.movesSurface = edit.movesSurface || added.movesSurface;
}

} // namespace

RenderTerrainVirtualTextures::RenderTerrainVirtualTextures(Allocator& allocator) noexcept
    : rows_(allocator), states_(allocator) {
}

Result<void> RenderTerrainVirtualTextures::Reserve(const SceneChangeList& changes,
                                                   usize rowCount) noexcept {
    if (auto reserved = rows_.ReserveTerrains(changes, rowCount); !reserved) {
        return reserved;
    }

    return states_.Size() < rowCount ? states_.TryResize(rowCount) : Result<void>::Success();
}

void RenderTerrainVirtualTextures::SyncRow(uint32 row, const RenderTerrainTable& table) noexcept {
    // Reserve가 본 적 없는 행은 테이블도 거절했다.
    if (row >= states_.Size()) {
        return;
    }

    Row& state = states_[row];
    const bool alive = table.IsRowAlive(row);
    bool known = rows_.Find(row) != nullptr;
    const bool draws = alive && !table.Desc(row).virtualTexture.textures.IsEmpty();
    if (known && (!draws || state.generation != table.Generation(row))) {
        rows_.Remove(row);
        known = false;
    }

    if (!draws) {
        return;
    }

    if (known) {
        rows_.Replace(row, PrimitiveDescOf(table, row));
        return;
    }

    rows_.Add(row, PrimitiveDescOf(table, row));
    state = Row{};
    state.generation = table.Generation(row);
}

void RenderTerrainVirtualTextures::Apply(const SceneChangeList& changes,
                                         const RenderTerrainTable& table) noexcept {
    // 다른 component가 들고 나도 LOD 격자의 칸이 바뀐다. 그래서 바뀐 행만 보지 않는다.
    settlesAll_ = settlesAll_ || table.ChangeCount() != tableChange_;
    tableChange_ = table.ChangeCount();
    for (const RenderTerrainId id : changes.terrainRemoves) {
        SyncRow(id.slot.index, table);
    }

    for (const RenderTerrainAdd& add : changes.terrainAdds) {
        SyncRow(add.id.slot.index, table);
    }

    for (const RenderTerrainUpdate& update : changes.terrainUpdates) {
        const uint32 row = update.id.slot.index;
        if (table.Find(update.id) == nullptr) {
            continue;
        }

        SyncRow(row, table);
        // 범위를 벗어난 값이 있으면 테이블이 거절했다.
        if (rows_.Find(row) != nullptr &&
            RenderTerrainTable::ValidateDesc(update.desc) == nullptr) {
            AddEdit(states_[row].edit, update.desc.virtualTextureEdit);
        }
    }

    for (const RenderTerrainEditorFlagsUpdate& update : changes.terrainEditorFlagUpdates) {
        const uint32 row = update.id.slot.index;
        if (table.Find(update.id) != nullptr && rows_.Find(row) != nullptr) {
            (void)rows_.SetFlags(row, table.SentFlags(row) | table.Desc(row).editorFlags);
        }
    }

    for (const RenderTerrainCustomPrimitiveDataUpdate& update :
         changes.terrainCustomPrimitiveDataUpdates) {
        // 값의 해시가 stamp에 있어 그대로인 행은 다시 그리지 않는다.
        settlesAll_ = settlesAll_ || (table.Find(update.id) != nullptr &&
                                      rows_.Find(update.id.slot.index) != nullptr);
    }
}

void RenderTerrainVirtualTextures::SetOverLimit(bool overLimit) noexcept {
    settlesAll_ = settlesAll_ || overLimit != overLimit_;
    overLimit_ = overLimit;
}

bool RenderTerrainVirtualTextures::UpdateMainPass(const RenderVirtualTextureVolumeTable& volumes,
                                                  bool enabled, bool shown,
                                                  RenderTerrainTable& table) noexcept {
    (void)rows_.Update(volumes, enabled, shown);
    // 값 교체는 테이블의 값을 게임이 보낸 것으로 되돌리고, 편집 선택은 Update를 거치지 않고 판정을
    // 바꾼다. 행이 적으므로 늘 모두 적는다.
    bool changed = false;
    for (const uint32 row : rows_.Rows()) {
        const uint32 flags = rows_.EffectiveFlags(row);
        changed = table.SetMainPass(row, (flags & RenderInstanceVisible) != 0,
                                    (flags & RenderInstanceCastShadow) != 0) ||
                  changed;
    }

    return changed;
}

bool RenderTerrainVirtualTextures::Draws(uint32 row,
                                         const RenderTerrainTable& table) const noexcept {
    return !overLimit_ && (rows_.Find(row)->flags & RenderInstanceVisible) != 0 &&
           table.LodCell(row) != NoTerrainLodCell;
}

void RenderTerrainVirtualTextures::CollectDamage(
    const RenderTerrainTable& table, const RenderMaterialTable& materials,
    const RenderVirtualTextureVolumeTable& volumes) noexcept {
    if (settlesAll_) {
        settlesAll_ = false;
        for (const uint32 row : rows_.Rows()) {
            const TerrainRenderDesc& desc = table.Desc(row);
            const bool draws = Draws(row, table);
            const Box<double> world(desc.bounds.origin - desc.bounds.boxExtent,
                                    desc.bounds.origin + desc.bounds.boxExtent);
            const bool changed =
                rows_.Settle(row, draws, draws ? StampOf(table, row, materials) : 0, world);
            Row& state = states_[row];
            const double lowest = desc.localBounds.center.z - desc.localBounds.extent.z;
            const double highest = desc.localBounds.center.z + desc.localBounds.extent.z;
            // 그림이 달라졌으면 component 전체가 이미 들어갔다.
            if (draws && !changed && !state.edit.IsEmpty()) {
                const TerrainVirtualTextureEditArea area = TerrainVirtualTextureEditAreaOf(
                    desc, state.edit, ReadsHeightPerPixel(desc, volumes),
                    math::Min(lowest, state.lowest), math::Max(highest, state.highest));
                rows_.DamagePart(row, area.box, area.pageMargin);
            }

            state.edit = RenderTerrainVirtualTextureEdit{};
            state.lowest = lowest;
            state.highest = highest;
        }
    }

    rows_.FinishSettling();
}

void RenderTerrainVirtualTextures::Clear() noexcept {
    rows_.Clear();
    states_.Clear();
    tableChange_ = 0;
    settlesAll_ = false;
    overLimit_ = false;
}

} // namespace rocks::render
