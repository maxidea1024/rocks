#include <Renderer/RenderVolumeLightmapTable.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace render_volume_lightmap_table_cpp {

constexpr uint32 NoRow = NumericLimits<uint32>::Max();
constexpr int32 MaximumBrickSize = 8;
constexpr usize FourByteTexelBytes = 4;
constexpr usize IndirectionEntryBytes = 4;
// 바탕의 색인 낱말이다: 아래 24 bit가 자기 벽돌 번호, 위 8 bit가 벽돌이 덮는 칸 수다.
constexpr uint32 BrickNumberMask = 0xFFFFFF;
constexpr uint32 BrickCellsShift = 24;
// 조각의 벽돌은 가장 고운 단계라 한 칸을 덮는다(Docs/Design/Ignis 9.5.2절).
constexpr uint32 PartBrickCells = 1;
// 없는 하늘 층(위쪽, 가림 없음)과 없는 그림자 층의 값이다.
constexpr uint32 OpenSkyColor = 0x00FF8080;
constexpr uint32 UnshadowedAlpha = 255;

usize Product(const IntVec3& value) noexcept {
    return static_cast<usize>(value.x) * static_cast<usize>(value.y) * static_cast<usize>(value.z);
}

usize IndexIn(const IntVec3& position, const IntVec3& dimensions) noexcept {
    return (static_cast<usize>(position.z) * static_cast<usize>(dimensions.y) +
            static_cast<usize>(position.y)) *
               static_cast<usize>(dimensions.x) +
           static_cast<usize>(position.x);
}

IntVec3 PositionOf(uint32 index, const IntVec3& dimensions) noexcept {
    const uint32 countX = static_cast<uint32>(dimensions.x);
    const uint32 countY = static_cast<uint32>(dimensions.y);
    return IntVec3(static_cast<int32>(index % countX), static_cast<int32>(index / countX % countY),
                   static_cast<int32>(index / countX / countY));
}

bool IsInside(const IntVec3& position, const IntVec3& dimensions) noexcept {
    return position.x >= 0 && position.y >= 0 && position.z >= 0 && position.x < dimensions.x &&
           position.y < dimensions.y && position.z < dimensions.z;
}

uint32 PackBytes(uint32 x, uint32 y, uint32 z, uint32 w) noexcept {
    return x | (y << 8) | (z << 16) | (w << 24);
}

uint32 PackEntry(const IntVec3& brick, uint32 cells) noexcept {
    return PackBytes(static_cast<uint32>(brick.x), static_cast<uint32>(brick.y),
                     static_cast<uint32>(brick.z), cells);
}

bool IsColorLayer(const RenderVolumeLightmapLayer& layer, usize texels) noexcept {
    return (layer.format == graphics::PixelFormat::RGBA8Unorm ||
            layer.format == graphics::PixelFormat::BGRA8Unorm) &&
           layer.texels.Size() == texels * FourByteTexelBytes;
}

// 층의 texel 하나를 RGBA 순서의 낱말로 읽는다.
uint32 ColorWord(const RenderVolumeLightmapLayer& layer, usize texel) noexcept {
    const uint8* bytes = layer.texels.Data() + texel * FourByteTexelBytes;
    const bool isBgra = layer.format == graphics::PixelFormat::BGRA8Unorm;
    return PackBytes(isBgra ? bytes[2] : bytes[0], bytes[1], isBgra ? bytes[0] : bytes[2],
                     bytes[3]);
}

uint32 AmbientWord(const RenderVolumeLightmapLayer& layer, usize texel) noexcept {
    const uint8* bytes = layer.texels.Data() + texel * FourByteTexelBytes;
    return PackBytes(bytes[0], bytes[1], bytes[2], bytes[3]);
}

// 순서를 지키며 값 하나를 뺀다(없으면 그대로).
void RemoveValue(Array<uint32>& values, uint32 value) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index] == value) {
            (void)values.TryRemoveAt(index);
            return;
        }
    }
}

// 커지는 순서로 줄 세우고 겹친 값을 하나로 줄인다.
void SortUnique(Array<uint32>& values) noexcept {
    algo::Sort(Span<uint32>(values.Data(), values.Size()));
    usize count = 0;
    for (usize index = 0; index < values.Size(); ++index) {
        if (count == 0 || values[count - 1] != values[index]) {
            values[count++] = values[index];
        }
    }

    (void)values.TryResize(count);
}

usize BrickTexels(uint32 brickSize) noexcept {
    const usize padded = static_cast<usize>(brickSize) + 1;
    return padded * padded * padded;
}

} // namespace render_volume_lightmap_table_cpp

RenderVolumeLightmapTable::RenderVolumeLightmapTable(Allocator& allocator) noexcept
    : rows_(allocator), uploading_(allocator), usedParts_(allocator), slotUsed_(allocator),
      merged_(allocator), dirtyCells_(allocator), edits_(allocator), sampleBricks_(allocator),
      baseRow_(render_volume_lightmap_table_cpp::NoRow),
      previewRow_(render_volume_lightmap_table_cpp::NoRow) {
}

const char* RenderVolumeLightmapTable::ValidateDesc(const RenderVolumeLightmapDesc& desc) noexcept {
    using namespace render_volume_lightmap_table_cpp;
    const Vec3d size = desc.bounds.max - desc.bounds.min;
    if (!desc.bounds.IsValid() || size.x <= 0.0 || size.y <= 0.0 || size.z <= 0.0) {
        return "the volume bounds are empty or not finite";
    }

    const IntVec3& cells = desc.indirectionDimensions;
    if (cells.x <= 0 || cells.y <= 0 || cells.z <= 0 ||
        static_cast<uint64>(cells.x) * static_cast<uint64>(cells.y) >
            NumericLimits<uint32>::Max() / static_cast<uint64>(cells.z)) {
        return "the indirection dimensions are out of range";
    }

    if (desc.brickSize < 1 || desc.brickSize > MaximumBrickSize) {
        return "the brick size is out of range";
    }

    const int32 padded = desc.brickSize + 1;
    const int32 extents[] = {desc.brickDataDimensions.x, desc.brickDataDimensions.y,
                             desc.brickDataDimensions.z};
    for (const int32 extent : extents) {
        if (extent <= 0 || extent % padded != 0 ||
            static_cast<uint32>(extent / padded) > VolumeLightmapMaxBricksPerAxis) {
            return "the brick atlas dimensions do not match the brick size";
        }
    }

    const usize texels = Product(desc.brickDataDimensions);
    if (desc.ambientVector.format != graphics::PixelFormat::RG11B10Ufloat ||
        desc.ambientVector.texels.Size() != texels * FourByteTexelBytes) {
        return "the ambient layer is missing or does not match the brick atlas";
    }

    for (const RenderVolumeLightmapLayer& layer : desc.shCoefficients) {
        if (!IsColorLayer(layer, texels)) {
            return "a SH coefficient layer is missing or does not match the brick atlas";
        }
    }

    if (!desc.skyBentNormal.texels.IsEmpty() && !IsColorLayer(desc.skyBentNormal, texels)) {
        return "the sky bent normal layer does not match the brick atlas";
    }

    if (!desc.directionalLightShadowing.texels.IsEmpty() &&
        (desc.directionalLightShadowing.format != graphics::PixelFormat::R8Unorm ||
         desc.directionalLightShadowing.texels.Size() != texels)) {
        return "the directional light shadowing layer does not match the brick atlas";
    }

    if (desc.indirection.IsEmpty() == desc.subLevelBrickPositions.IsEmpty()) {
        return "a volume needs either an indirection or sub level brick positions";
    }

    if (desc.isPreview && !desc.IsBase()) {
        return "a preview volume needs an indirection";
    }

    const IntVec3 bricks = desc.brickDataDimensions / padded;
    if (desc.IsBase()) {
        if (desc.indirection.Size() != Product(cells) * IndirectionEntryBytes) {
            return "the indirection does not match its dimensions";
        }

        for (usize cell = 0; cell < Product(cells); ++cell) {
            const uint8* entry = desc.indirection.Data() + cell * IndirectionEntryBytes;
            if (entry[3] == 0 || !IsInside(IntVec3(entry[0], entry[1], entry[2]), bricks)) {
                return "an indirection cell points outside the brick atlas";
            }
        }

        return nullptr;
    }

    if (desc.subLevelBrickPositions.Size() > Product(bricks)) {
        return "there are more sub level brick positions than bricks";
    }

    // 고칠 칸을 이진 탐색으로 찾으므로 순서가 있어야 한다.
    usize previous = 0;
    for (usize brick = 0; brick < desc.subLevelBrickPositions.Size(); ++brick) {
        const IntVec3& position = desc.subLevelBrickPositions[brick];
        if (!IsInside(position, cells)) {
            return "a sub level brick position is outside the indirection";
        }

        const usize cell = IndexIn(position, cells);
        if (brick != 0 && cell <= previous) {
            return "the sub level brick positions repeat or are not in z, y, x order";
        }

        previous = cell;
    }

    return nullptr;
}

Result<void> RenderVolumeLightmapTable::Reserve(const SceneChangeList& changes) noexcept {
    usize count = rows_.Size();
    for (const RenderVolumeLightmapAdd& add : changes.volumeLightmapAdds) {
        const uint32 index = add.id.slot.index;
        if (!add.id.IsNull() && index < RenderIdIndexLimit) {
            count = math::Max(count, index + usize{1});
        }
    }

    if (auto reserved = rows_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    // 목록에 넣는 일이 실패하지 않게 행의 수만큼 잡아 둔다.
    for (Array<uint32>* const list : {&uploading_, &usedParts_}) {
        if (auto reserved = list->TryEnsureCapacity(count); !reserved) {
            return reserved;
        }
    }

    while (rows_.Size() < count) {
        (void)rows_.TryEmplaceBack(rows_.GetAllocator());
    }

    return Result<void>::Success();
}

bool RenderVolumeLightmapTable::IsLive(RenderVolumeLightmapId id) const noexcept {
    return !id.IsNull() && id.slot.index < rows_.Size() && rows_[id.slot.index].alive &&
           rows_[id.slot.index].generation == id.slot.generation;
}

void RenderVolumeLightmapTable::Violation(const char* command, RenderVolumeLightmapId id,
                                          const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render volume lightmap {Command} ignored for volume {Index}:{Generation}: "
               "{Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

uint32 RenderVolumeLightmapTable::ShownBase() const noexcept {
    using namespace render_volume_lightmap_table_cpp;
    if (previewRow_ != NoRow) {
        return previewRow_;
    }

    return baseRow_ != NoRow && rows_[baseRow_].isUsed ? baseRow_ : NoRow;
}

void RenderVolumeLightmapTable::FollowShownBase(uint32 previous) noexcept {
    const uint32 shown = ShownBase();
    if (shown == previous) {
        return;
    }

    isRebuildNeeded_ = true;
    if (shown != render_volume_lightmap_table_cpp::NoRow) {
        grid_ = rows_[shown].grid;
    }
}

void RenderVolumeLightmapTable::MarkPartCells(const Row& row) noexcept {
    // 미리보기가 켜진 동안의 색인에는 조각이 없다. 끌 때 전부 다시 만든다.
    if (previewRow_ != render_volume_lightmap_table_cpp::NoRow) {
        return;
    }

    // 전부 다시 만들 때는 칸을 모으지 않는다. 바탕이 꺼져 있는 동안이 그렇다.
    if (!isRebuildNeeded_ && !dirtyCells_.TryAppend(row.positions.View())) {
        isRebuildNeeded_ = true;
    }
}

void RenderVolumeLightmapTable::StartUsing(uint32 row) noexcept {
    const uint32 previous = ShownBase();
    Row& volume = rows_[row];
    volume.isUsed = true;
    if (volume.isBase) {
        if (volume.isPreview) {
            if (previewRow_ != render_volume_lightmap_table_cpp::NoRow) {
                rows_[previewRow_].isUsed = false;
            }

            previewRow_ = row;
        }

        FollowShownBase(previous);
        return;
    }

    MarkPartCells(volume);
    // Reserve가 자리를 잡아 두었다.
    (void)usedParts_.TryInsert(row, volume.isCell ? usize{usedCellPartCount_} : usedParts_.Size());
    usedCellPartCount_ += volume.isCell ? 1u : 0u;
}

void RenderVolumeLightmapTable::StopUsing(uint32 row) noexcept {
    Row& volume = rows_[row];
    if (!volume.isUsed) {
        return;
    }

    const uint32 previous = ShownBase();
    volume.isUsed = false;
    if (volume.isBase) {
        if (row == previewRow_) {
            previewRow_ = render_volume_lightmap_table_cpp::NoRow;
        }

        FollowShownBase(previous);
        return;
    }

    MarkPartCells(volume);
    render_volume_lightmap_table_cpp::RemoveValue(usedParts_, row);
    usedCellPartCount_ -= volume.isCell ? 1u : 0u;
}

void RenderVolumeLightmapTable::StopUploading(uint32 row) noexcept {
    if (rows_[row].state == RenderVolumeLightmapState::Uploading) {
        render_volume_lightmap_table_cpp::RemoveValue(uploading_, row);
    }
}

void RenderVolumeLightmapTable::Reject(uint32 row, ErrorCode error, const char* reason) noexcept {
    Row& volume = rows_[row];
    StopUsing(row);
    StopUploading(row);
    ReleaseSlots(volume);
    volume.uploadedBricks = 0;
    volume.state = RenderVolumeLightmapState::Rejected;
    volume.texels = Array<uint32>(rows_.GetAllocator());
    volume.indirection = Array<uint32>(rows_.GetAllocator());
    volume.positions = Array<uint32>(rows_.GetAllocator());
    if (row == baseRow_) {
        baseRow_ = render_volume_lightmap_table_cpp::NoRow;
    }

    if (volume.status != nullptr) {
        volume.status->PublishRejected(error);
    }

    Log::Warning(LogRenderer,
                 "Volume lightmap {Index}:{Generation} is not used: {Reason} ({Error})", row,
                 volume.generation, reason, ErrorCodeName(error));
}

void RenderVolumeLightmapTable::RejectAll(ErrorCode error, const char* reason) noexcept {
    for (uint32 index = 0; index < rows_.Size(); ++index) {
        if (rows_[index].alive && rows_[index].state != RenderVolumeLightmapState::Rejected) {
            Reject(index, error, reason);
        }
    }

    residentLayout_ = VolumeLightmapLayout{};
}

void RenderVolumeLightmapTable::RejectUploading(ErrorCode error, const char* reason) noexcept {
    // 거부한 행은 목록에서 빠진다.
    while (!uploading_.IsEmpty()) {
        Reject(uploading_[0], error, reason);
    }
}

bool RenderVolumeLightmapTable::RejectPlacedPreviews() noexcept {
    bool hasRejected = false;
    for (uint32 index = 0; index < rows_.Size(); ++index) {
        if (rows_[index].isPreview && rows_[index].isPlaced) {
            Reject(index, ErrorCode::CapacityExceeded, "a published volume needs its place");
            hasRejected = true;
        }
    }

    return hasRejected;
}

void RenderVolumeLightmapTable::ReleaseSlots(Row& row) noexcept {
    if (row.isPlaced) {
        for (const uint32 slot : row.slots) {
            slotUsed_[slot] = false;
        }

        usedSlotCount_ -= row.brickCount;
    }

    row.isPlaced = false;
    row.slots = Array<uint32>(rows_.GetAllocator());
}

uint32 RenderVolumeLightmapTable::AcceptedParts() const noexcept {
    uint32 count = 0;
    for (const Row& row : rows_) {
        count +=
            row.alive && !row.isBase && row.state != RenderVolumeLightmapState::Rejected ? 1u : 0u;
    }

    return count;
}

void RenderVolumeLightmapTable::Remove(RenderVolumeLightmapId id) noexcept {
    const uint32 index = id.slot.index;
    if (index == baseRow_ && AcceptedParts() != 0) {
        Violation("remove", id, "the base volume still has sub level volumes");
        return;
    }

    Row& row = rows_[index];
    StopUsing(index);
    StopUploading(index);
    ReleaseSlots(row);
    if (index == baseRow_) {
        baseRow_ = render_volume_lightmap_table_cpp::NoRow;
    }

    const uint32 generation = row.generation;
    row = Row(rows_.GetAllocator());
    row.generation = generation;
}

Result<void> RenderVolumeLightmapTable::CopyBricks(Row& row,
                                                   const RenderVolumeLightmapDesc& desc) noexcept {
    using namespace render_volume_lightmap_table_cpp;
    const int32 padded = desc.brickSize + 1;
    const IntVec3 bricks = desc.brickDataDimensions / padded;
    if (desc.IsBase()) {
        if (auto sized = row.indirection.TryResize(Product(desc.indirectionDimensions)); !sized) {
            return sized;
        }

        // atlas 끝의 쓰지 않는 벽돌은 올리지 않는다.
        uint32 brickCount = 0;
        for (usize cell = 0; cell < row.indirection.Size(); ++cell) {
            const uint8* entry = desc.indirection.Data() + cell * IndirectionEntryBytes;
            const uint32 brick =
                static_cast<uint32>(IndexIn(IntVec3(entry[0], entry[1], entry[2]), bricks));
            row.indirection[cell] = brick | (static_cast<uint32>(entry[3]) << BrickCellsShift);
            brickCount = math::Max(brickCount, brick + 1);
        }

        row.brickCount = brickCount;
    } else {
        if (auto sized = row.positions.TryResize(desc.subLevelBrickPositions.Size()); !sized) {
            return sized;
        }

        row.firstCell = desc.subLevelBrickPositions[0];
        row.lastCell = row.firstCell;
        for (usize brick = 0; brick < row.positions.Size(); ++brick) {
            const IntVec3& position = desc.subLevelBrickPositions[brick];
            row.positions[brick] =
                static_cast<uint32>(IndexIn(position, desc.indirectionDimensions));
            row.firstCell = IntVec3(math::Min(row.firstCell.x, position.x),
                                    math::Min(row.firstCell.y, position.y),
                                    math::Min(row.firstCell.z, position.z));
            row.lastCell = IntVec3(math::Max(row.lastCell.x, position.x),
                                   math::Max(row.lastCell.y, position.y),
                                   math::Max(row.lastCell.z, position.z));
        }

        row.brickCount = static_cast<uint32>(row.positions.Size());
    }

    const usize brickTexels = BrickTexels(row.brickSize);
    if (auto sized =
            row.texels.TryResize(row.brickCount * brickTexels * usize{VolumeLightmapTexelWords});
        !sized) {
        return sized;
    }

    uint32* words = row.texels.Data();
    for (uint32 brick = 0; brick < row.brickCount; ++brick) {
        const IntVec3 first = IntVec3(static_cast<int32>(brick % static_cast<uint32>(bricks.x)),
                                      static_cast<int32>(brick / static_cast<uint32>(bricks.x) %
                                                         static_cast<uint32>(bricks.y)),
                                      static_cast<int32>(brick / (static_cast<uint32>(bricks.x) *
                                                                  static_cast<uint32>(bricks.y)))) *
                              padded;
        for (usize index = 0; index < brickTexels; ++index) {
            const int32 local = static_cast<int32>(index);
            const usize texel = IndexIn(
                first + IntVec3(local % padded, local / padded % padded, local / (padded * padded)),
                desc.brickDataDimensions);
            *words++ = AmbientWord(desc.ambientVector, texel);
            for (const RenderVolumeLightmapLayer& layer : desc.shCoefficients) {
                *words++ = ColorWord(layer, texel);
            }

            const uint32 sky = desc.skyBentNormal.texels.IsEmpty()
                                   ? OpenSkyColor
                                   : ColorWord(desc.skyBentNormal, texel) & BrickNumberMask;
            const uint32 shadowing = desc.directionalLightShadowing.texels.IsEmpty()
                                         ? UnshadowedAlpha
                                         : desc.directionalLightShadowing.texels[texel];
            *words++ = sky | (shadowing << BrickCellsShift);
        }
    }

    return Result<void>::Success();
}

void RenderVolumeLightmapTable::Add(const RenderVolumeLightmapAdd& add) noexcept {
    using namespace render_volume_lightmap_table_cpp;
    const uint32 index = add.id.slot.index;
    if (add.id.IsNull() || index >= rows_.Size()) {
        Violation("add", add.id, "null volume id or index exceeds RenderIdIndexLimit");
        return;
    }

    Row& row = rows_[index];
    if (row.alive) {
        Violation("add", add.id, "volume index is already live");
        return;
    }

    if (add.id.slot.generation <= row.generation) {
        Violation("add", add.id, "generation is not newer than the removed volume");
        return;
    }

    const RenderVolumeLightmapDesc& desc = add.desc;
    row.alive = true;
    row.generation = add.id.slot.generation;
    row.isBase = desc.IsBase();
    row.isPreview = row.isBase && desc.isPreview;
    row.isCell = !row.isBase && desc.isCell;
    row.status = desc.status;
    if (const char* reason = ValidateDesc(desc)) {
        Reject(index, ErrorCode::InvalidArgument, reason);
        return;
    }

    if (row.isBase && !row.isPreview && baseRow_ != NoRow) {
        Reject(index, ErrorCode::AlreadyExists, "the scene already has a base volume");
        return;
    }

    if (!row.isBase) {
        if (baseRow_ == NoRow || rows_[baseRow_].state != RenderVolumeLightmapState::Ready) {
            Reject(index, ErrorCode::NotReady, "the base volume is not ready");
            return;
        }

        // 격자가 다르면 벽돌이 엉뚱한 칸에 들어간다(따로 구웠거나 범위가 바뀐 뒤 굽지 않은 자료).
        const Row& base = rows_[baseRow_];
        if (desc.bounds.min != base.grid.bounds.min || desc.bounds.max != base.grid.bounds.max ||
            desc.indirectionDimensions != base.grid.dimensions ||
            static_cast<uint32>(desc.brickSize) != base.brickSize) {
            Reject(index, ErrorCode::InvalidArgument,
                   "its grid differs from the base volume, so it was baked apart from it");
            return;
        }
    }

    row.grid = VolumeLightmapGrid{desc.bounds, desc.indirectionDimensions};
    row.brickSize = static_cast<uint32>(desc.brickSize);
    if (auto copied = CopyBricks(row, desc); !copied) {
        Reject(index, copied.Error(), "its bricks could not be copied");
        return;
    }

    row.state = RenderVolumeLightmapState::Uploading;
    // Reserve가 자리를 잡아 두었다.
    (void)uploading_.TryPushBack(index);

    if (row.isBase && !row.isPreview) {
        baseRow_ = index;
    }
}

void RenderVolumeLightmapTable::Use(const RenderVolumeLightmapUse& use) noexcept {
    if (!IsLive(use.id)) {
        Violation("use", use.id, "volume id is not live");
        return;
    }

    Row& row = rows_[use.id.slot.index];
    // 준비를 본 게임 lane이 켜는 사이에 텍스처를 잃을 수 있다. 상태가 알리므로 위반이 아니다.
    if (row.state == RenderVolumeLightmapState::Rejected) {
        return;
    }

    if (use.used && row.state != RenderVolumeLightmapState::Ready) {
        Violation("use", use.id, "the volume is not ready");
        return;
    }

    if (row.isUsed == use.used) {
        return;
    }

    if (use.used) {
        StartUsing(use.id.slot.index);
    } else {
        StopUsing(use.id.slot.index);
    }
}

void RenderVolumeLightmapTable::Apply(const SceneChangeList& changes) noexcept {
    for (const RenderVolumeLightmapId id : changes.volumeLightmapRemoves) {
        if (!IsLive(id)) {
            Violation("remove", id, "volume id is not live");
        } else if (id.slot.index != baseRow_) {
            Remove(id);
        }
    }

    // 바탕은 조각이 모두 빠진 뒤에 지운다.
    for (const RenderVolumeLightmapId id : changes.volumeLightmapRemoves) {
        if (IsLive(id) && id.slot.index == baseRow_) {
            Remove(id);
        }
    }

    for (const bool isBase : {true, false}) {
        for (const RenderVolumeLightmapAdd& add : changes.volumeLightmapAdds) {
            if (add.desc.IsBase() == isBase) {
                Add(add);
            }
        }
    }

    for (const RenderVolumeLightmapUse& use : changes.volumeLightmapUses) {
        Use(use);
    }
}

bool RenderVolumeLightmapTable::IsEnabled() const noexcept {
    return ShownBase() != render_volume_lightmap_table_cpp::NoRow;
}

RenderVolumeLightmapState
RenderVolumeLightmapTable::StateOf(RenderVolumeLightmapId id) const noexcept {
    return IsLive(id) ? rows_[id.slot.index].state : RenderVolumeLightmapState::Rejected;
}

uint32 RenderVolumeLightmapTable::PendingBrickCount() const noexcept {
    uint32 count = 0;
    for (const uint32 row : uploading_) {
        count += rows_[row].brickCount - rows_[row].uploadedBricks;
    }

    return count;
}

uint32 RenderVolumeLightmapTable::UsedSlotEnd() const noexcept {
    usize end = slotUsed_.Size();
    while (end != 0 && !slotUsed_[end - 1]) {
        --end;
    }

    return static_cast<uint32>(end);
}

const char* RenderVolumeLightmapTable::FindLayout(const Row& volume,
                                                  const VolumeLightmapUploadLimits& limits,
                                                  VolumeLightmapLayout& next,
                                                  ErrorCode& error) const noexcept {
    using namespace render_volume_lightmap_table_cpp;
    // 쓰는 자리가 없으면 옛 배치를 이을 까닭이 없다(벽돌 크기가 다른 새 바탕일 수 있다).
    const VolumeLightmapLayout current = usedSlotCount_ == 0 ? VolumeLightmapLayout{} : layout_;
    const uint64 required = static_cast<uint64>(usedSlotCount_) + volume.brickCount;
    if (required > NumericLimits<uint32>::Max()) {
        error = ErrorCode::CapacityExceeded;
        return "there are too many bricks";
    }

    if (!current.IsEmpty() && current.brickSize != volume.brickSize) {
        error = ErrorCode::InvalidArgument;
        return "its brick size differs from the volumes that are already in the textures";
    }

    // 조각은 바탕의 칸만 고치므로 바탕만 본다.
    uint64 cells = 0;
    for (const Row& other : rows_) {
        if (other.isBase && (other.isPlaced || &other == &volume)) {
            cells = math::Max(cells, other.grid.CellCount());
        }
    }

    next = current;
    if (current.IsEmpty() || current.Capacity() < required || !current.FitsIndirection(cells)) {
        // 빈 자리가 사이에 있으면 쓰는 자리의 끝이 수보다 뒤다. 거기까지 옮겨 담아야 한다.
        const uint32 slots =
            math::Max(static_cast<uint32>(required), current.IsEmpty() ? 0u : UsedSlotEnd());
        auto grown =
            GrowVolumeLightmapLayout(current, volume.brickSize, cells, slots, limits.textureSize3D);
        if (!grown) {
            error = grown.Error();
            return "its bricks and indirection do not fit in the 3D texture size limit of the "
                   "device";
        }

        next = grown.Value();
    }

    return nullptr;
}

Result<void> RenderVolumeLightmapTable::Place(uint32 row,
                                              const VolumeLightmapUploadLimits& limits) noexcept {
    using namespace render_volume_lightmap_table_cpp;
    Row& volume = rows_[row];
    if (volume.isBase && volume.indirection.Size() > limits.bufferBytes / IndirectionEntryBytes) {
        Reject(row, ErrorCode::CapacityExceeded,
               "its indirection does not fit in one storage buffer of the device");
        return Result<void>::Success();
    }

    VolumeLightmapLayout next;
    ErrorCode error = ErrorCode::None;
    const char* reason = FindLayout(volume, limits, next, error);
    // 잠깐 쓰는 미리보기가 게시된 볼륨을 막지 않게 한다.
    if (reason != nullptr && !volume.isPreview && RejectPlacedPreviews()) {
        reason = FindLayout(volume, limits, next, error);
    }

    if (reason != nullptr) {
        Reject(row, error, reason);
        return Result<void>::Success();
    }

    if (auto sized = volume.slots.TryResize(volume.brickCount); !sized) {
        return sized;
    }

    if (auto sized = slotUsed_.TryResize(next.Capacity()); !sized) {
        return sized;
    }

    if (next != layout_) {
        layout_ = next;
        isRebuildNeeded_ = true;
    }

    uint32 assigned = 0;
    for (uint32 slot = 0; assigned < volume.brickCount; ++slot) {
        if (!slotUsed_[slot]) {
            slotUsed_[slot] = true;
            volume.slots[assigned++] = slot;
        }
    }

    volume.isPlaced = true;
    usedSlotCount_ += volume.brickCount;
    return Result<void>::Success();
}

uint32 RenderVolumeLightmapTable::EntryOf(uint32 cell) const noexcept {
    using namespace render_volume_lightmap_table_cpp;
    const IntVec3 position = PositionOf(cell, grid_.dimensions);
    // 덮는 마지막 조각이 이긴다.
    for (usize index = usedParts_.Size(); index != 0; --index) {
        const Row& row = rows_[usedParts_[index - 1]];
        if (position.x < row.firstCell.x || position.y < row.firstCell.y ||
            position.z < row.firstCell.z || position.x > row.lastCell.x ||
            position.y > row.lastCell.y || position.z > row.lastCell.z) {
            continue;
        }

        const usize brick = algo::BinarySearch(row.positions.View(), cell);
        if (brick != algo::NotFound) {
            return PackEntry(layout_.BrickOf(row.slots[brick]), PartBrickCells);
        }
    }

    const Row& base = rows_[baseRow_];
    const uint32 word = base.indirection[cell];
    return PackEntry(layout_.BrickOf(base.slots[word & BrickNumberMask]), word >> BrickCellsShift);
}

Result<void> RenderVolumeLightmapTable::RebuildIndirection() noexcept {
    using namespace render_volume_lightmap_table_cpp;
    const uint32 shown = ShownBase();
    const Row& base = rows_[shown];
    if (auto sized = merged_.TryResize(base.indirection.Size()); !sized) {
        return sized;
    }

    for (usize cell = 0; cell < merged_.Size(); ++cell) {
        const uint32 word = base.indirection[cell];
        merged_[cell] =
            PackEntry(layout_.BrickOf(base.slots[word & BrickNumberMask]), word >> BrickCellsShift);
    }

    // 미리보기는 조각을 받지 않는다.
    for (usize index = 0; index < usedParts_.Size() && shown == baseRow_; ++index) {
        const Row& row = rows_[usedParts_[index]];
        for (uint32 brick = 0; brick < row.brickCount; ++brick) {
            merged_[row.positions[brick]] =
                PackEntry(layout_.BrickOf(row.slots[brick]), PartBrickCells);
        }
    }

    return Result<void>::Success();
}

Result<void> RenderVolumeLightmapTable::UpdateIndirection(VolumeLightmapUploadPlan& out) noexcept {
    using namespace render_volume_lightmap_table_cpp;
    // 새 텍스처에는 색인이 없다. 옛 배치의 값도 새 배치에서는 다른 벽돌을 가리킨다.
    isRebuildNeeded_ = isRebuildNeeded_ || residentLayout_ != layout_;
    if (!IsEnabled()) {
        // 다시 켤 때 전부 만든다(바탕을 끄면 isRebuildNeeded_가 참이고, 색인을 올릴 때까지 남는다).
        areSampleBricksDirty_ = areSampleBricksDirty_ || !merged_.IsEmpty();
        merged_.Clear();
        return Result<void>::Success();
    }

    if (isRebuildNeeded_) {
        areSampleBricksDirty_ = true;
        if (auto rebuilt = RebuildIndirection(); !rebuilt) {
            return rebuilt;
        }

        out.indirection = merged_.View();
        return Result<void>::Success();
    }

    if (dirtyCells_.IsEmpty()) {
        return Result<void>::Success();
    }

    SortUnique(dirtyCells_);
    if (auto sized = edits_.TryResize(dirtyCells_.Size()); !sized) {
        return sized;
    }

    areSampleBricksDirty_ = true;
    for (usize index = 0; index < dirtyCells_.Size(); ++index) {
        const uint32 cell = dirtyCells_[index];
        merged_[cell] = EntryOf(cell);
        edits_[index] = {cell, merged_[cell]};
    }

    // 칸 번호까지 올리는 것이 더 크면 전체를 올린다.
    if (edits_.Size() * sizeof(VolumeLightmapCellEdit) > merged_.Size() * sizeof(uint32)) {
        out.indirection = merged_.View();
    } else {
        out.cellEdits = edits_.View();
    }

    return Result<void>::Success();
}

Result<Span<const VolumeLightmapSampleBrick>> RenderVolumeLightmapTable::SampleBricks() noexcept {
    using namespace render_volume_lightmap_table_cpp;
    using Bricks = Result<Span<const VolumeLightmapSampleBrick>>;
    if (!areSampleBricksDirty_) {
        return Bricks::Success(sampleBricks_.View());
    }

    sampleBricks_.Clear();
    if (!merged_.IsEmpty()) {
        const uint32 shown = ShownBase();
        const Row& base = rows_[shown];
        if (auto reserved = sampleBricks_.TryReserve(usedSlotCount_); !reserved) {
            return Bricks::Failure(reserved.Error());
        }

        Array<bool> isListed(sampleBricks_.GetAllocator());
        if (auto sized = isListed.TryResize(base.brickCount); !sized) {
            return Bricks::Failure(sized.Error());
        }

        // 고운 벽돌이나 조각이 거친 벽돌의 칸을 덮는다. 첫 칸이 덮인 벽돌도 나머지 칸은 화면에
        // 쓰이므로 모든 칸을 본다. 벽돌은 자기 크기의 배수 자리에 놓인다.
        const uint32 countX = static_cast<uint32>(grid_.dimensions.x);
        const uint32 countY = static_cast<uint32>(grid_.dimensions.y);
        for (usize index = 0; index < base.indirection.Size(); ++index) {
            const uint32 word = base.indirection[index];
            const uint32 number = word & BrickNumberMask;
            if (isListed[number]) {
                continue;
            }

            isListed[number] = true;
            const uint32 cell = static_cast<uint32>(index);
            const uint32 cells = word >> BrickCellsShift;
            const uint32 x = cell % countX;
            const uint32 y = cell / countX % countY;
            const uint32 z = cell / countX / countY;
            const uint32 firstCell =
                ((z - z % cells) * countY + y - y % cells) * countX + x - x % cells;
            const VolumeLightmapSampleBrick brick{
                firstCell, PackEntry(layout_.BrickOf(base.slots[number]), cells)};
            if (auto pushed = sampleBricks_.TryPushBack(brick); !pushed) {
                return Bricks::Failure(pushed.Error());
            }
        }

        for (usize part = 0; part < usedParts_.Size() && shown == baseRow_; ++part) {
            const Row& row = rows_[usedParts_[part]];
            for (uint32 index = 0; index < row.brickCount; ++index) {
                const VolumeLightmapSampleBrick brick{
                    row.positions[index],
                    PackEntry(layout_.BrickOf(row.slots[index]), PartBrickCells)};
                if (auto pushed = sampleBricks_.TryPushBack(brick); !pushed) {
                    return Bricks::Failure(pushed.Error());
                }
            }
        }
    }

    areSampleBricksDirty_ = false;
    return Bricks::Success(sampleBricks_.View());
}

Result<void> RenderVolumeLightmapTable::Plan(const VolumeLightmapUploadLimits& limits,
                                             VolumeLightmapUploadPlan& out) noexcept {
    using namespace render_volume_lightmap_table_cpp;
    out.layout = VolumeLightmapLayout{};
    out.previous = VolumeLightmapLayout{};
    out.copiedSlots = 0;
    out.uploads.Clear();
    out.indirection = Span<const uint32>();
    out.cellEdits = Span<const VolumeLightmapCellEdit>();
    for (usize index = 0; index < uploading_.Size();) {
        const usize count = uploading_.Size();
        const uint32 row = uploading_[index];
        if (!rows_[row].isPlaced) {
            if (auto placed = Place(row, limits); !placed) {
                return placed;
            }
        }

        // 거부된 행은 목록에서 빠진다. 앞의 행이 빠졌을 수도 있으므로 처음부터 다시 본다.
        index = uploading_.Size() == count ? index + 1 : 0;
    }

    if (auto updated = UpdateIndirection(out); !updated) {
        return updated;
    }

    if (usedSlotCount_ == 0) {
        layout_ = VolumeLightmapLayout{};
        return Result<void>::Success();
    }

    out.layout = layout_;
    if (!residentLayout_.IsEmpty() && residentLayout_ != layout_) {
        // 이미 올린 벽돌은 옛 텍스처에만 있다.
        for (const Row& row : rows_) {
            for (uint32 brick = 0; brick < row.uploadedBricks; ++brick) {
                out.copiedSlots = math::Max(out.copiedSlots, row.slots[brick] + 1);
            }
        }

        if (out.copiedSlots != 0) {
            out.previous = residentLayout_;
        }
    }

    const usize brickWords = BrickTexels(layout_.brickSize) * usize{VolumeLightmapTexelWords};
    const uint64 byteBudget = limits.brickBytes / (brickWords * sizeof(uint32));
    uint32 budget = static_cast<uint32>(
        math::Max(uint64{1}, math::Min(byteBudget, static_cast<uint64>(limits.bricks))));
    for (const uint32 index : uploading_) {
        if (budget == 0) {
            break;
        }

        const Row& row = rows_[index];
        VolumeLightmapBrickUpload upload;
        upload.row = index;
        upload.brickCount = math::Min(budget, row.brickCount - row.uploadedBricks);
        upload.slots = row.slots.View().Slice(row.uploadedBricks, upload.brickCount);
        upload.texels = row.texels.View().Slice(row.uploadedBricks * brickWords,
                                                upload.brickCount * brickWords);
        if (auto pushed = out.uploads.TryPushBack(upload); !pushed) {
            return pushed;
        }

        budget -= upload.brickCount;
    }

    return Result<void>::Success();
}

void RenderVolumeLightmapTable::Commit(const VolumeLightmapUploadPlan& plan) noexcept {
    residentLayout_ = plan.layout;
    for (const VolumeLightmapBrickUpload& upload : plan.uploads) {
        Row& row = rows_[upload.row];
        row.uploadedBricks += upload.brickCount;
        if (row.uploadedBricks == row.brickCount) {
            row.texels = Array<uint32>(rows_.GetAllocator());
            StopUploading(upload.row);
            row.state = RenderVolumeLightmapState::Ready;
            if (row.status != nullptr) {
                row.status->PublishReady();
            }
        }
    }

    if (plan.WritesIndirection()) {
        isRebuildNeeded_ = false;
        dirtyCells_.Clear();
    }
}

} // namespace rocks::render
