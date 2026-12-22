// 지형 proxy의 렌더 자료 넣기와 Tryout 복제(Docs/Design/Terrain 3.10.3절 "Tryout").
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainHeightmap.h>
#include <Terrain/TerrainAllocator.h>

#include <Base/Compiler.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/NativeEditData.h>
#include <World/World.h>

namespace rocks {

bool TerrainProxy::TakePendingHeightmapSlot(IntVec2 componentBase,
                                            TerrainHeightmapSlot& out) noexcept {
    for (usize index = 0; index < pendingHeightmapSlots_.Size(); ++index) {
        if (pendingHeightmapSlots_[index].sectionBase == componentBase) {
            out = Move(pendingHeightmapSlots_[index].slot);
            (void)pendingHeightmapSlots_.TryRemoveAtSwap(index);
            return true;
        }
    }

    return false;
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

// byte 형식(같은 프로세스 안 복제만 — 판 번호는 짝이 맞는지만 본다):
//   u8 판, u32 heightmap 수, heightmap마다 {i32 너비, i32 높이, i32 mip 수, mip 사슬 byte},
//   u32 자리 수, 자리마다 {i32 sectionBase x·y, u32 heightmap 번호, i32 texelOffset x·y,
//   f32 scaleBias 넷, f64 상자 최소·최대 여섯, u32 LOD 오차 수, f32 LOD 오차, u32 높이 묶음 수,
//   묶음마다 f32 최소·최대}
constexpr uint8 TerrainRenderCopyVersion = 2;

void TerrainRenderCopyWriteInt(ByteWriter& writer, int32 value) noexcept {
    writer.WriteU32LE(static_cast<uint32>(value));
}

int32 TerrainRenderCopyReadInt(ByteReader& reader) noexcept {
    return static_cast<int32>(reader.ReadU32LE());
}

void TerrainRenderCopyWriteVec(ByteWriter& writer, const Vec3d& value) noexcept {
    writer.WriteF64LE(value.x);
    writer.WriteF64LE(value.y);
    writer.WriteF64LE(value.z);
}

Vec3d TerrainRenderCopyReadVec(ByteReader& reader) noexcept {
    const double x = reader.ReadF64LE();
    const double y = reader.ReadF64LE();
    const double z = reader.ReadF64LE();
    return Vec3d(x, y, z);
}

// 자리 하나를 쓴다.
void TerrainRenderCopyWriteSlot(ByteWriter& writer, IntVec2 sectionBase, uint32 heightmap,
                                const TerrainHeightmapSlot& slot) noexcept {
    TerrainRenderCopyWriteInt(writer, sectionBase.x);
    TerrainRenderCopyWriteInt(writer, sectionBase.y);
    writer.WriteU32LE(heightmap);
    TerrainRenderCopyWriteInt(writer, slot.texelOffset.x);
    TerrainRenderCopyWriteInt(writer, slot.texelOffset.y);
    writer.WriteF32LE(slot.scaleBias.x);
    writer.WriteF32LE(slot.scaleBias.y);
    writer.WriteF32LE(slot.scaleBias.z);
    writer.WriteF32LE(slot.scaleBias.w);
    TerrainRenderCopyWriteVec(writer, slot.localBox.min);
    TerrainRenderCopyWriteVec(writer, slot.localBox.max);
    writer.WriteU32LE(static_cast<uint32>(slot.mipToMipMaxDeltas.Size()));
    for (const float delta : slot.mipToMipMaxDeltas) {
        writer.WriteF32LE(delta);
    }

    writer.WriteU32LE(static_cast<uint32>(slot.heightBlocks.Size()));
    for (const Vec2& block : slot.heightBlocks) {
        writer.WriteF32LE(block.x);
        writer.WriteF32LE(block.y);
    }
}

// heightmap들을 읽는다.
Result<void>
TerrainRenderCopyReadHeightmaps(ByteReader& reader,
                                Array<SharedPtr<TerrainHeightmap>>& heightmaps) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        const int32 width = TerrainRenderCopyReadInt(reader);
        const int32 height = TerrainRenderCopyReadInt(reader);
        const int32 mips = TerrainRenderCopyReadInt(reader);
        // 사슬 크기를 셈하기 전에 범위를 본다(int32 자리 옮김이 정의된 범위).
        constexpr int32 maxMips = 31;
        if (reader.Failed() || width < 1 || height < 1 || mips < 1 || mips > maxMips) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 가장 큰 mip이 남은 byte에 들어야 한다. 그러면 사슬 크기의 합이 usize를 넘지 않는다.
        if (static_cast<usize>(width) * static_cast<usize>(height) >
            reader.Remaining() / TerrainHeightmap::BytesPerTexel) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const Span<const uint8> bytes =
            reader.Take(TerrainHeightmap::MipChainByteSize(IntVec2(width, height), mips));
        if (reader.Failed()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        Array<uint8> chain(TerrainAllocator());
        if (auto appended = chain.TryAppend(bytes); !appended) {
            return appended;
        }

        auto made = TerrainHeightmap::Create(IntVec2(width, height), mips, Move(chain));
        if (!made) {
            return Result<void>::Failure(
                made.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData : made.Error());
        }

        if (auto added = heightmaps.TryPushBack(Move(made.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 자리들을 읽는다. 모자란 입력은 부르는 쪽이 reader 상태로 안다.
Result<void> TerrainRenderCopyReadSlots(ByteReader& reader,
                                        Span<const SharedPtr<TerrainHeightmap>> heightmaps,
                                        Array<TerrainPendingHeightmapSlot>& out) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainPendingHeightmapSlot pending;
        TerrainHeightmapSlot& slot = pending.slot;
        pending.sectionBase.x = TerrainRenderCopyReadInt(reader);
        pending.sectionBase.y = TerrainRenderCopyReadInt(reader);
        const uint32 heightmap = reader.ReadU32LE();
        slot.texelOffset.x = TerrainRenderCopyReadInt(reader);
        slot.texelOffset.y = TerrainRenderCopyReadInt(reader);
        slot.scaleBias.x = reader.ReadF32LE();
        slot.scaleBias.y = reader.ReadF32LE();
        slot.scaleBias.z = reader.ReadF32LE();
        slot.scaleBias.w = reader.ReadF32LE();
        slot.localBox.min = TerrainRenderCopyReadVec(reader);
        slot.localBox.max = TerrainRenderCopyReadVec(reader);
        const uint32 deltas = reader.ReadU32LE();
        if (reader.Failed() || heightmap >= heightmaps.Size() ||
            !reader.CanRead(static_cast<usize>(deltas) * sizeof(float))) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        slot.heightmap = heightmaps[heightmap];
        if (auto resized = slot.mipToMipMaxDeltas.TryResize(deltas); !resized) {
            return resized;
        }

        for (float& delta : slot.mipToMipMaxDeltas) {
            delta = reader.ReadF32LE();
        }

        const uint32 blocks = reader.ReadU32LE();
        if (reader.Failed() || !reader.CanRead(static_cast<usize>(blocks) * sizeof(Vec2))) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto resized = slot.heightBlocks.TryResize(blocks); !resized) {
            return resized;
        }

        for (Vec2& block : slot.heightBlocks) {
            block.x = reader.ReadF32LE();
            block.y = reader.ReadF32LE();
        }

        if (auto added = out.TryPushBack(Move(pending)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TerrainProxy::WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
    if (out.Purpose() != NativeEditDataPurpose::Tryout || !HasWorld()) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = TerrainComponents(components); !listed) {
        return listed;
    }

    // 나누어 쓰는 heightmap은 한 번만 쓴다. 자리는 heightmap 뒤에 붙이므로 따로 모은다.
    Array<SharedPtr<TerrainHeightmap>> heightmaps(TerrainAllocator());
    Array<uint8> slotBytes(TerrainAllocator());
    ByteWriter slotWriter(slotBytes);
    uint32 slotCount = 0;
    usize chainBytes = 0;
    World& world = GetWorld();
    for (const ObjectHandle component : components) {
        auto read = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                const TerrainHeightmapSlot& slot = value.HeightmapSlot();
                if (!slot.heightmap) {
                    return Result<void>::Success();
                }

                usize index = 0;
                while (index < heightmaps.Size() && !(heightmaps[index] == slot.heightmap)) {
                    ++index;
                }

                if (index == heightmaps.Size()) {
                    if (auto added = heightmaps.TryPushBack(slot.heightmap); !added) {
                        return added;
                    }

                    chainBytes += slot.heightmap->MipChain().Size();
                }

                TerrainRenderCopyWriteSlot(slotWriter, value.sectionBase,
                                           static_cast<uint32>(index), slot);
                ++slotCount;
                return slotWriter.Status();
            });
        if (!read) {
            return read;
        }
    }

    if (heightmaps.IsEmpty()) {
        return Result<void>::Success();
    }

    // mip 사슬이 크므로 자리를 먼저 잡고 헤더 값과 사슬을 이어 쓴다(사본을 하나 더 만들지 않는다).
    if (auto reserved = out.Reserve(chainBytes + slotBytes.Size()); !reserved) {
        return reserved;
    }

    Array<uint8> header(TerrainAllocator());
    {
        ByteWriter writer(header);
        writer.WriteU8(TerrainRenderCopyVersion);
        writer.WriteU32LE(static_cast<uint32>(heightmaps.Size()));
        if (auto written = writer.Status(); !written) {
            return written;
        }
    }

    for (const SharedPtr<TerrainHeightmap>& heightmap : heightmaps) {
        {
            ByteWriter writer(header);
            TerrainRenderCopyWriteInt(writer, heightmap->Size().x);
            TerrainRenderCopyWriteInt(writer, heightmap->Size().y);
            TerrainRenderCopyWriteInt(writer, heightmap->MipCount());
            if (auto written = writer.Status(); !written) {
                return written;
            }
        }

        if (auto written = out.Write(header.View()); !written) {
            return written;
        }

        header.Clear();
        if (auto written = out.Write(heightmap->MipChain()); !written) {
            return written;
        }
    }

    ByteWriter writer(header);
    writer.WriteU32LE(slotCount);
    if (auto written = writer.Status(); !written) {
        return written;
    }

    if (auto written = out.Write(header.View()); !written) {
        return written;
    }

    return out.Write(slotBytes.View());
}

Result<void> TerrainProxy::ReadNativeEditData(NativeEditDataReader& in) noexcept {
    pendingHeightmapSlots_.Clear();
    if (in.Bytes().Size() == 0) {
        return Result<void>::Success();
    }

    ByteReader reader(in.Bytes());
    if (reader.ReadU8() != TerrainRenderCopyVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<SharedPtr<TerrainHeightmap>> heightmaps(TerrainAllocator());
    if (auto read = TerrainRenderCopyReadHeightmaps(reader, heightmaps); !read) {
        return read;
    }

    Array<TerrainPendingHeightmapSlot> slots(TerrainAllocator());
    if (auto read = TerrainRenderCopyReadSlots(reader, heightmaps.View(), slots); !read) {
        return read;
    }

    if (!reader.AtEnd()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    pendingHeightmapSlots_ = Move(slots);
    return Result<void>::Success();
}

#endif

} // namespace rocks
