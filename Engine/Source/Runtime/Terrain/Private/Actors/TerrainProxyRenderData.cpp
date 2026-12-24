// 지형 proxy의 렌더 자료 넣기와 Tryout 복제(Docs/Design/Terrain 3.10.3절 "Tryout").
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>

#include <Base/Compiler.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/NativeEditData.h>
#include <World/World.h>

namespace rocks {

bool TerrainProxy::TakePendingRenderData(IntVec2 componentBase,
                                         TerrainPendingRenderData& out) noexcept {
    for (usize index = 0; index < pendingRenderData_.Size(); ++index) {
        if (pendingRenderData_[index].sectionBase == componentBase) {
            out = Move(pendingRenderData_[index]);
            (void)pendingRenderData_.TryRemoveAtSwap(index);
            return true;
        }
    }

    return false;
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

// byte 형식(같은 프로세스 안 복제만 — 판 번호는 짝이 맞는지만 본다):
//   u8 판, u32 텍스처 수, 텍스처마다 {i32 너비, i32 높이, i32 mip 수, mip 사슬 byte},
//   u32 자리 수, 자리마다 {i32 sectionBase x·y, u32 heightmap 번호, i32 texelOffset x·y,
//   f32 scaleBias 넷, f64 상자 최소·최대 여섯, u32 LOD 오차 수, f32 LOD 오차, u32 높이 묶음 수,
//   묶음마다 f32 최소·최대, u8 weightmap 묶음 있음, 있으면 {u32 텍스처 수, u32 텍스처 번호,
//   u32 배치 수, 배치마다 {u64 layer info id 높은 쪽·낮은 쪽, u32 이름 byte 수, 이름, i32 자기
//   텍스처 번호, i32 channel}}}
// heightmap과 weightmap은 한 텍스처 목록을 쓴다.
constexpr uint8 TerrainRenderCopyVersion = 3;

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

// component가 쓰는 텍스처 목록이다. 여러 component가 나누는 텍스처는 한 번만 넣는다.
struct TerrainRenderCopyTextures {
    Array<SharedPtr<TerrainRenderTexture>> textures{TerrainAllocator()};
    usize chainBytes = 0;

    Result<uint32> Add(const SharedPtr<TerrainRenderTexture>& texture) noexcept {
        for (usize index = 0; index < textures.Size(); ++index) {
            if (textures[index] == texture) {
                return Result<uint32>::Success(static_cast<uint32>(index));
            }
        }

        if (auto added = textures.TryPushBack(texture); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        chainBytes += TerrainRenderTexture::MipChainByteSize(texture->Size(), texture->MipCount());
        return Result<uint32>::Success(static_cast<uint32>(textures.Size() - 1));
    }
};

// weightmap 묶음을 쓴다. 이름은 pool 밖에서 읽으므로 글로 쓴다.
Result<void> TerrainRenderCopyWriteWeightmaps(ByteWriter& writer, NamePool& names,
                                              const TerrainWeightmaps* weightmaps,
                                              TerrainRenderCopyTextures& textures) noexcept {
    writer.WriteU8(weightmaps != nullptr ? 1 : 0);
    if (weightmaps == nullptr) {
        return writer.Status();
    }

    writer.WriteU32LE(static_cast<uint32>(weightmaps->textures.Size()));
    for (const SharedPtr<TerrainRenderTexture>& texture : weightmaps->textures) {
        auto index = textures.Add(texture);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        writer.WriteU32LE(index.Value());
    }

    writer.WriteU32LE(static_cast<uint32>(weightmaps->allocations.Size()));
    for (const TerrainWeightmapAllocation& allocation : weightmaps->allocations) {
        writer.WriteU64LE(allocation.layerInfo.asset.value.high);
        writer.WriteU64LE(allocation.layerInfo.asset.value.low);
        NameLease lease;
        if (!allocation.layerName.IsNone()) {
            auto acquired = names.Acquire(allocation.layerName);
            if (!acquired) {
                return Result<void>::Failure(acquired.Error());
            }

            lease = Move(acquired.Value());
        }

        const StringView text = lease ? lease.View() : StringView();
        writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
        TerrainRenderCopyWriteInt(writer, allocation.textureIndex);
        TerrainRenderCopyWriteInt(writer, allocation.channel);
    }

    return writer.Status();
}

// weightmap 묶음을 읽는다. 배치의 범위는 등록할 때 TerrainWeightmaps::Create가 본다.
Result<void> TerrainRenderCopyReadWeightmaps(ByteReader& reader,
                                             Span<const SharedPtr<TerrainRenderTexture>> textures,
                                             TerrainPendingRenderData& out) noexcept {
    const uint8 present = reader.ReadU8();
    if (reader.Failed() || present > 1) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.hasWeightmaps = present == 1;
    if (!out.hasWeightmaps) {
        return Result<void>::Success();
    }

    const uint32 textureCount = reader.ReadU32LE();
    for (uint32 index = 0; index < textureCount; ++index) {
        const uint32 texture = reader.ReadU32LE();
        if (reader.Failed() || texture >= textures.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto added = out.weightmapTextures.TryPushBack(textures[texture]); !added) {
            return added;
        }
    }

    const uint32 allocationCount = reader.ReadU32LE();
    for (uint32 index = 0; index < allocationCount; ++index) {
        AssetId layerInfo;
        layerInfo.value.high = reader.ReadU64LE();
        layerInfo.value.low = reader.ReadU64LE();
        const Span<const uint8> name = reader.Take(reader.ReadU32LE());
        TerrainWeightmapAllocation allocation(TerrainAllocator());
        allocation.textureIndex = TerrainRenderCopyReadInt(reader);
        allocation.channel = TerrainRenderCopyReadInt(reader);
        const StringView text(reinterpret_cast<const char*>(name.Data()), name.Size());
        if (reader.Failed() || !text.IsValidUtf8()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto assigned = allocation.layerInfo.TryAssign(layerInfo, StringView()); !assigned) {
            return assigned;
        }

        String layerName(TerrainAllocator());
        if (auto assigned = layerName.TryAssign(text); !assigned) {
            return assigned;
        }

        if (auto added = out.allocations.TryPushBack(Move(allocation)); !added) {
            return added;
        }

        if (auto added = out.layerNames.TryPushBack(Move(layerName)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 텍스처들을 읽는다.
Result<void>
TerrainRenderCopyReadTextures(ByteReader& reader,
                              Array<SharedPtr<TerrainRenderTexture>>& textures) noexcept {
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
            reader.Remaining() / TerrainRenderTexture::BytesPerTexel) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const Span<const uint8> bytes =
            reader.Take(TerrainRenderTexture::MipChainByteSize(IntVec2(width, height), mips));
        if (reader.Failed()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        Array<uint8> chain(TerrainAllocator());
        if (auto appended = chain.TryAppend(bytes); !appended) {
            return appended;
        }

        auto made = TerrainRenderTexture::Create(IntVec2(width, height), mips, Move(chain));
        if (!made) {
            return Result<void>::Failure(
                made.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData : made.Error());
        }

        if (auto added = textures.TryPushBack(Move(made.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 자리들을 읽는다. 모자란 입력은 부르는 쪽이 reader 상태로 안다.
Result<void> TerrainRenderCopyReadSlots(ByteReader& reader,
                                        Span<const SharedPtr<TerrainRenderTexture>> textures,
                                        Array<TerrainPendingRenderData>& out) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainPendingRenderData pending;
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
        if (reader.Failed() || heightmap >= textures.Size() ||
            !reader.CanRead(static_cast<usize>(deltas) * sizeof(float))) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        slot.heightmap = textures[heightmap];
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

        if (auto read = TerrainRenderCopyReadWeightmaps(reader, textures, pending); !read) {
            return read;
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

    // 자리는 텍스처 뒤에 붙이므로 따로 모은다.
    TerrainRenderCopyTextures textures;
    Array<uint8> slotBytes(TerrainAllocator());
    ByteWriter slotWriter(slotBytes);
    uint32 slotCount = 0;
    World& world = GetWorld();
    NamePool& names = *world.Objects().Names();
    for (const ObjectHandle component : components) {
        auto read = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                const TerrainHeightmapSlot& slot = value.HeightmapSlot();
                if (!slot.heightmap) {
                    return Result<void>::Success();
                }

                auto heightmap = textures.Add(slot.heightmap);
                if (!heightmap) {
                    return Result<void>::Failure(heightmap.Error());
                }

                TerrainRenderCopyWriteSlot(slotWriter, value.sectionBase, heightmap.Value(), slot);
                ++slotCount;
                return TerrainRenderCopyWriteWeightmaps(slotWriter, names, value.Weightmaps().Get(),
                                                        textures);
            });
        if (!read) {
            return read;
        }
    }

    if (textures.textures.IsEmpty()) {
        return Result<void>::Success();
    }

    // mip 사슬이 크므로 자리를 먼저 잡고 헤더 값과 사슬을 이어 쓴다(사본을 하나 더 만들지 않는다).
    if (auto reserved = out.Reserve(textures.chainBytes + slotBytes.Size()); !reserved) {
        return reserved;
    }

    Array<uint8> header(TerrainAllocator());
    {
        ByteWriter writer(header);
        writer.WriteU8(TerrainRenderCopyVersion);
        writer.WriteU32LE(static_cast<uint32>(textures.textures.Size()));
        if (auto written = writer.Status(); !written) {
            return written;
        }
    }

    Array<uint8> unpacked(TerrainAllocator());
    for (const SharedPtr<TerrainRenderTexture>& texture : textures.textures) {
        {
            ByteWriter writer(header);
            TerrainRenderCopyWriteInt(writer, texture->Size().x);
            TerrainRenderCopyWriteInt(writer, texture->Size().y);
            TerrainRenderCopyWriteInt(writer, texture->MipCount());
            if (auto written = writer.Status(); !written) {
                return written;
            }
        }

        if (auto written = out.Write(header.View()); !written) {
            return written;
        }

        header.Clear();
        if (texture->IsPacked()) {
            if (auto copied = texture->CopyMipChain(unpacked); !copied) {
                return copied;
            }
        }

        if (auto written = out.Write(texture->IsPacked() ? unpacked.View() : texture->MipChain());
            !written) {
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
    pendingRenderData_.Clear();
    if (in.Bytes().Size() == 0) {
        return Result<void>::Success();
    }

    ByteReader reader(in.Bytes());
    if (reader.ReadU8() != TerrainRenderCopyVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
    if (auto read = TerrainRenderCopyReadTextures(reader, textures); !read) {
        return read;
    }

    Array<TerrainPendingRenderData> slots(TerrainAllocator());
    if (auto read = TerrainRenderCopyReadSlots(reader, textures.View(), slots); !read) {
        return read;
    }

    if (!reader.AtEnd()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    pendingRenderData_ = Move(slots);
    return Result<void>::Success();
}

#endif

} // namespace rocks
