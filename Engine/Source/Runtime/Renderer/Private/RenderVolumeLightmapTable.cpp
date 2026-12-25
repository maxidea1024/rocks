#include <Renderer/RenderVolumeLightmapTable.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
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

usize BrickTexels(uint32 brickSize) noexcept {
    const usize padded = static_cast<usize>(brickSize) + 1;
    return padded * padded * padded;
}

} // namespace render_volume_lightmap_table_cpp

RenderVolumeLightmapTable::RenderVolumeLightmapTable(Allocator& allocator) noexcept
    : rows_(allocator), slotUsed_(allocator), merged_(allocator), sampleBricks_(allocator),
      baseRow_(render_volume_lightmap_table_cpp::NoRow) {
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

    for (const IntVec3& position : desc.subLevelBrickPositions) {
        if (!IsInside(position, cells)) {
            return "a sub level brick position is outside the indirection";
        }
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

void RenderVolumeLightmapTable::Reject(uint32 row, ErrorCode error, const char* reason) noexcept {
    Row& volume = rows_[row];
    ReleaseSlots(volume);
    isMergeDirty_ = isMergeDirty_ || volume.isUsed;
    volume.isUsed = false;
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
    for (uint32 index = 0; index < rows_.Size(); ++index) {
        if (rows_[index].alive && rows_[index].state == RenderVolumeLightmapState::Uploading) {
            Reject(index, error, reason);
        }
    }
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
    isMergeDirty_ = isMergeDirty_ || row.isUsed;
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

        for (usize brick = 0; brick < row.positions.Size(); ++brick) {
            row.positions[brick] = static_cast<uint32>(
                IndexIn(desc.subLevelBrickPositions[brick], desc.indirectionDimensions));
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
    row.status = desc.status;
    row.addSerial = nextSerial_++;
    if (const char* reason = ValidateDesc(desc)) {
        Reject(index, ErrorCode::InvalidArgument, reason);
        return;
    }

    if (row.isBase && baseRow_ != NoRow) {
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
        if (desc.bounds.min != base.bounds.min || desc.bounds.max != base.bounds.max ||
            desc.indirectionDimensions != base.indirectionDimensions ||
            static_cast<uint32>(desc.brickSize) != base.brickSize) {
            Reject(index, ErrorCode::InvalidArgument,
                   "its grid differs from the base volume, so it was baked apart from it");
            return;
        }
    }

    row.bounds = desc.bounds;
    row.indirectionDimensions = desc.indirectionDimensions;
    row.brickSize = static_cast<uint32>(desc.brickSize);
    row.state = RenderVolumeLightmapState::Uploading;
    if (auto copied = CopyBricks(row, desc); !copied) {
        Reject(index, copied.Error(), "its bricks could not be copied");
        return;
    }

    if (row.isBase) {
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

    row.isUsed = use.used;
    row.useSerial = nextSerial_++;
    isMergeDirty_ = true;
    if (row.isBase) {
        bounds_ = row.bounds;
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
    return baseRow_ != render_volume_lightmap_table_cpp::NoRow && rows_[baseRow_].isUsed;
}

RenderVolumeLightmapState
RenderVolumeLightmapTable::StateOf(RenderVolumeLightmapId id) const noexcept {
    return IsLive(id) ? rows_[id.slot.index].state : RenderVolumeLightmapState::Rejected;
}

uint32 RenderVolumeLightmapTable::PendingBrickCount() const noexcept {
    uint32 count = 0;
    for (const Row& row : rows_) {
        if (row.alive && row.state == RenderVolumeLightmapState::Uploading) {
            count += row.brickCount - row.uploadedBricks;
        }
    }

    return count;
}

uint32 RenderVolumeLightmapTable::NextUploading(uint64 afterSerial) const noexcept {
    uint32 next = render_volume_lightmap_table_cpp::NoRow;
    for (uint32 index = 0; index < rows_.Size(); ++index) {
        const Row& row = rows_[index];
        if (row.alive && row.state == RenderVolumeLightmapState::Uploading &&
            row.addSerial > afterSerial &&
            (next == render_volume_lightmap_table_cpp::NoRow ||
             row.addSerial < rows_[next].addSerial)) {
            next = index;
        }
    }

    return next;
}

uint32 RenderVolumeLightmapTable::NextUsedPart(uint64 afterSerial) const noexcept {
    uint32 next = render_volume_lightmap_table_cpp::NoRow;
    for (uint32 index = 0; index < rows_.Size(); ++index) {
        const Row& row = rows_[index];
        if (row.alive && row.isUsed && !row.isBase && row.useSerial > afterSerial &&
            (next == render_volume_lightmap_table_cpp::NoRow ||
             row.useSerial < rows_[next].useSerial)) {
            next = index;
        }
    }

    return next;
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

    // 쓰는 자리가 없으면 옛 배치를 이을 까닭이 없다(벽돌 크기가 다른 새 바탕일 수 있다).
    const VolumeLightmapLayout current = usedSlotCount_ == 0 ? VolumeLightmapLayout{} : layout_;
    const uint64 required = static_cast<uint64>(usedSlotCount_) + volume.brickCount;
    if (required > NumericLimits<uint32>::Max()) {
        Reject(row, ErrorCode::CapacityExceeded, "there are too many bricks");
        return Result<void>::Success();
    }

    VolumeLightmapLayout next = current;
    if (current.IsEmpty() || current.Capacity() < required) {
        auto grown =
            GrowVolumeLightmapLayout(current, volume.brickSize, volume.indirectionDimensions,
                                     static_cast<uint32>(required), limits.textureSize3D);
        if (!grown) {
            Reject(row, grown.Error(),
                   "its bricks do not fit in the 3D texture size limit of the device");
            return Result<void>::Success();
        }

        next = grown.Value();
    }

    if (auto sized = volume.slots.TryResize(volume.brickCount); !sized) {
        return sized;
    }

    if (auto sized = slotUsed_.TryResize(next.Capacity()); !sized) {
        return sized;
    }

    if (next != layout_) {
        layout_ = next;
        isMergeDirty_ = true;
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

Result<void> RenderVolumeLightmapTable::MergeIndirection() noexcept {
    using namespace render_volume_lightmap_table_cpp;
    if (!isMergeDirty_) {
        return Result<void>::Success();
    }

    if (!IsEnabled()) {
        merged_.Clear();
        areSampleBricksDirty_ = true;
        isMergeDirty_ = false;
        isIndirectionPending_ = false;
        return Result<void>::Success();
    }

    const Row& base = rows_[baseRow_];
    if (auto sized = merged_.TryResize(base.indirection.Size()); !sized) {
        return sized;
    }

    for (usize cell = 0; cell < merged_.Size(); ++cell) {
        const uint32 entry = base.indirection[cell];
        merged_[cell] = PackEntry(layout_.BrickOf(base.slots[entry & BrickNumberMask]),
                                  entry >> BrickCellsShift);
    }

    // 켠 차례로 덮어쓴다. 겹치면 나중에 켠 조각이 이긴다.
    for (uint32 part = NextUsedPart(0); part != NoRow; part = NextUsedPart(rows_[part].useSerial)) {
        const Row& row = rows_[part];
        for (uint32 brick = 0; brick < row.brickCount; ++brick) {
            merged_[row.positions[brick]] =
                PackEntry(layout_.BrickOf(row.slots[brick]), PartBrickCells);
        }
    }

    isMergeDirty_ = false;
    isIndirectionPending_ = true;
    areSampleBricksDirty_ = true;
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
        const Row& base = rows_[baseRow_];
        if (auto reserved = sampleBricks_.TryReserve(usedSlotCount_); !reserved) {
            return Bricks::Failure(reserved.Error());
        }

        Array<bool> isListed(sampleBricks_.GetAllocator());
        if (auto sized = isListed.TryResize(base.brickCount); !sized) {
            return Bricks::Failure(sized.Error());
        }

        // 고운 벽돌이나 조각이 거친 벽돌의 칸을 덮는다. 첫 칸이 덮인 벽돌도 나머지 칸은 화면에
        // 쓰이므로 모든 칸을 본다. 벽돌은 자기 크기의 배수 자리에 놓인다.
        const uint32 countX = static_cast<uint32>(layout_.indirectionDimensions.x);
        const uint32 countY = static_cast<uint32>(layout_.indirectionDimensions.y);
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

        for (uint32 part = NextUsedPart(0); part != NoRow;
             part = NextUsedPart(rows_[part].useSerial)) {
            const Row& row = rows_[part];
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
    for (uint32 row = NextUploading(0); row != NoRow; row = NextUploading(rows_[row].addSerial)) {
        if (rows_[row].isPlaced) {
            continue;
        }

        if (auto placed = Place(row, limits); !placed) {
            return placed;
        }
    }

    if (auto merged = MergeIndirection(); !merged) {
        return merged;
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
    for (uint32 index = NextUploading(0); index != NoRow && budget != 0;
         index = NextUploading(rows_[index].addSerial)) {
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

    if (isIndirectionPending_) {
        out.indirection = merged_.View();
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
            row.state = RenderVolumeLightmapState::Ready;
            if (row.status != nullptr) {
                row.status->PublishReady();
            }
        }
    }

    if (!plan.indirection.IsEmpty()) {
        isIndirectionPending_ = false;
    }
}

} // namespace rocks::render
