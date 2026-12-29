#include <Renderer/TerrainFieldScene.h>

#include <Core/Math/MathUtility.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/RenderTerrainTable.h>

namespace rocks::render {

namespace {

bool IsReadyTexture(const RenderHandleTable& handles, RenderTextureRef texture) noexcept {
    auto state = handles.State(RenderHandle{texture.slot});
    return state && state.Value() == RenderResourceState::Ready;
}

// 같은 텍스처가 이어지는 순서다.
bool IsBefore(const TerrainFieldEntry& left, const TerrainFieldEntry& right) noexcept {
    const uint32 leftKeys[] = {left.heightmap.slot.index, left.heightmap.slot.generation,
                               left.holes.slot.index, left.holes.slot.generation, left.row};
    const uint32 rightKeys[] = {right.heightmap.slot.index, right.heightmap.slot.generation,
                                right.holes.slot.index, right.holes.slot.generation, right.row};
    for (usize index = 0; index < sizeof(leftKeys) / sizeof(leftKeys[0]); ++index) {
        if (leftKeys[index] != rightKeys[index]) {
            return leftKeys[index] < rightKeys[index];
        }
    }

    return false;
}

} // namespace

bool TerrainFieldEntry::operator==(const TerrainFieldEntry& other) const noexcept {
    // worldToLocal은 localToWorld에서 나온다.
    return row == other.row && gpuRow == other.gpuRow && inDistanceField == other.inDistanceField &&
           hasCard == other.hasCard && bounds.min == other.bounds.min &&
           bounds.max == other.bounds.max && localToWorld == other.localToWorld &&
           subsectionQuads == other.subsectionQuads && subsections == other.subsections &&
           heightmap == other.heightmap && heightmapRevision == other.heightmapRevision &&
           heightmapScaleBias == other.heightmapScaleBias && heightmapSize == other.heightmapSize &&
           lodBias == other.lodBias && holes == other.holes && holeChannel == other.holeChannel &&
           holeRevision == other.holeRevision && holeScaleBias == other.holeScaleBias &&
           holeOffset == other.holeOffset;
}

TerrainFieldScene::TerrainFieldScene(Allocator& allocator) noexcept
    : rows_(allocator), entries_(allocator), modified_(allocator) {
}

Result<void> TerrainFieldScene::Update(const RenderTerrainTable& table,
                                       const TerrainFieldInput& input) noexcept {
    modified_.Clear();
    everything_ = false;
    Result<void> updated = UpdateRows(table, input);
    if (updated && listDirty_) {
        updated = RebuildEntries();
    }

    if (!updated) {
        // 어디까지 냈는지 모른다. 모두 비우고 다음 갱신이 처음부터 만든다.
        rows_.Clear();
        entries_.Clear();
        modified_.Clear();
        waitingCount_ = 0;
        listDirty_ = false;
        everything_ = true;
    }

    return updated;
}

Result<void> TerrainFieldScene::UpdateRows(const RenderTerrainTable& table,
                                           const TerrainFieldInput& input) noexcept {
    if (rows_.Size() < table.RowCount()) {
        if (auto grown = rows_.TryResize(table.RowCount()); !grown) {
            return grown;
        }
    }

    const bool rethickened = input.thickness != thickness_;
    thickness_ = input.thickness;
    waitingCount_ = 0;
    for (uint32 index = 0; index < rows_.Size(); ++index) {
        Row& row = rows_[index];
        const bool alive = input.enabled && index < table.RowCount() && table.IsRowAlive(index) &&
                           table.GpuRow(index) != NoTerrainGpuRow;
        const bool wasListed = row.wanted && row.ready;
        if (!alive) {
            row.wanted = false;
        } else if (!row.wanted || row.revision != table.Revision(index) ||
                   row.entry.gpuRow != table.GpuRow(index)) {
            TerrainFieldEntry entry;
            const bool wanted = MakeEntry(table, index, entry);
            row.revision = table.Revision(index);
            if (wanted && !(row.wanted && row.entry == entry)) {
                row.ready = row.wanted && row.ready && row.entry.heightmap == entry.heightmap &&
                            row.entry.holes == entry.holes;
                row.entry = entry;
                row.stale = true;
                listDirty_ = true;
            }

            row.wanted = wanted;
        }

        const bool listed = row.wanted && row.ready;
        listDirty_ = listDirty_ || listed != wasListed;
        waitingCount_ += row.wanted && !row.ready ? 1u : 0u;
        // 텍스처를 기다리는 동안은 이미 합친 것을 그대로 둔다.
        const bool removes = row.built && (!row.wanted || (listed && (row.stale || rethickened)));
        const bool adds = listed && (!row.built || row.stale || rethickened);
        if (removes) {
            if (auto pushed = modified_.TryPushBack(row.builtBounds); !pushed) {
                return pushed;
            }

            row.built = false;
        }

        if (adds) {
            if (auto pushed = modified_.TryPushBack(row.entry.bounds); !pushed) {
                return pushed;
            }

            row.built = true;
            row.stale = false;
            row.builtBounds = row.entry.bounds;
        }
    }

    return Result<void>::Success();
}

bool TerrainFieldScene::MakeEntry(const RenderTerrainTable& table, uint32 row,
                                  TerrainFieldEntry& out) noexcept {
    const TerrainRenderDesc& desc = table.Desc(row);
    if (!desc.visibleInMainPass ||
        (!desc.affectDistanceFieldLighting && !desc.affectDynamicIndirectLighting)) {
        return false;
    }

    auto inverse = desc.localToWorld.TryInverse();
    if (!inverse) {
        return false;
    }

    out.row = row;
    out.gpuRow = table.GpuRow(row);
    out.inDistanceField = desc.affectDistanceFieldLighting;
    out.hasCard = desc.affectDynamicIndirectLighting;
    out.bounds = Box<double>(desc.bounds.origin - desc.bounds.boxExtent,
                             desc.bounds.origin + desc.bounds.boxExtent);
    out.localToWorld = desc.localToWorld;
    out.worldToLocal = inverse.Value();
    out.subsectionQuads = desc.subsectionSizeQuads;
    out.subsections = desc.numSubsections;
    out.heightmap = desc.heightmap;
    out.heightmapRevision = desc.heightmapRevision;
    out.heightmapScaleBias = desc.heightmapScaleBias;
    out.heightmapSize = desc.heightmapSize;
    out.lodBias = desc.lodBias;
    if (!desc.holeWeightmap.IsNull()) {
        out.holes = desc.holeWeightmap;
        out.holeChannel = desc.holeChannel;
        out.holeRevision = desc.holeRevision;
        out.holeScaleBias = desc.weightmapScaleBias;
        out.holeOffset = desc.weightmapSubsectionOffset;
    }

    return true;
}

Result<void> TerrainFieldScene::RebuildEntries() noexcept {
    entries_.Clear();
    for (const Row& row : rows_) {
        if (row.wanted && row.ready) {
            if (auto pushed = entries_.TryPushBack(row.entry); !pushed) {
                return pushed;
            }
        }
    }

    entries_.Sort(&IsBefore);
    listDirty_ = false;
    return Result<void>::Success();
}

void TerrainFieldScene::UpdateReadiness(const RenderHandleTable& handles) noexcept {
    for (Row& row : rows_) {
        if (row.wanted && !row.ready && IsReadyTexture(handles, row.entry.heightmap) &&
            (row.entry.holes.IsNull() || IsReadyTexture(handles, row.entry.holes))) {
            row.ready = true;
            listDirty_ = true;
        }
    }
}

} // namespace rocks::render
