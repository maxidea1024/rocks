// 스트리밍 셀 조명 몫의 byte 변환이다(Docs/Design/Ignis 14.17.5절).
#include <StaticLighting/LightingPart.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Serialization/StickyArchiveReader.h>
#include <Serialization/StickyArchiveWriter.h>

#include "LightingTables.h"

namespace rocks {

namespace lighting_part {

// "RLPT"다(little endian).
constexpr uint32 Magic = 0x54504c52u;

// 빈 ref를 적는 번호다.
constexpr uint32 NoBulk = NumericLimits<uint32>::Max();

// 구역 원소 하나의 가장 작은 byte 수다. 읽기가 개수를 믿고 메모리를 잡기 전에 남은 byte와 견준다.
constexpr usize GuidBytes = 16;
constexpr usize KeyBytes = 16;
constexpr usize AtlasBytes = GuidBytes * 4;
constexpr usize InstanceMinimumBytes = KeyBytes;
constexpr usize LightMinimumBytes = KeyBytes;
constexpr usize VolumeMinimumBytes = GuidBytes;
constexpr usize IntVectorBytes = 12;

using BulkNumbers = HashMap<uint32, uint32>;

class PartWriter {
public:
    PartWriter(Allocator& allocator, const BulkNumbers& numbers) noexcept
        : archive(allocator), numbers_(numbers) {
    }

    void Vector(const Vec4& value) noexcept {
        archive.F32(value.x);
        archive.F32(value.y);
        archive.F32(value.z);
        archive.F32(value.w);
    }

    void Vector(const Vec3d& value) noexcept {
        archive.F64(value.x);
        archive.F64(value.y);
        archive.F64(value.z);
    }

    void Vector(const IntVec3& value) noexcept {
        archive.I32(value.x);
        archive.I32(value.y);
        archive.I32(value.z);
    }

    void Key(const LightBakeKey& key) noexcept {
        archive.U64(key.high);
        archive.U64(key.low);
    }

    void Count(usize count) noexcept {
        if (count > NumericLimits<uint32>::Max()) {
            invalid = true;
        }

        archive.U32(static_cast<uint32>(count));
    }

    void Bulk(const BulkDataRef& ref) noexcept {
        if (ref.IsEmpty()) {
            archive.U32(NoBulk);
            return;
        }

        const uint32* number = numbers_.Find(ref.bulkId);
        invalid = invalid || number == nullptr;
        archive.U32(number != nullptr ? *number : NoBulk);
    }

    void Layer(const VolumeLightmapLayer& layer) noexcept {
        archive.U8(layer.pixelFormat);
        Bulk(layer.data);
    }

    StickyArchiveWriter archive;
    bool invalid = false;

private:
    const BulkNumbers& numbers_;
};

class PartReader {
public:
    PartReader(Span<const uint8> bytes, Span<const BulkDataRef> bulk) noexcept
        : archive(bytes), bulk_(bulk) {
    }

    void Vector(Vec4& value) noexcept {
        value.x = archive.F32();
        value.y = archive.F32();
        value.z = archive.F32();
        value.w = archive.F32();
    }

    void Vector(Vec3d& value) noexcept {
        value.x = archive.F64();
        value.y = archive.F64();
        value.z = archive.F64();
    }

    void Vector(IntVec3& value) noexcept {
        value.x = archive.I32();
        value.y = archive.I32();
        value.z = archive.I32();
    }

    void Key(LightBakeKey& key) noexcept {
        key.high = archive.U64();
        key.low = archive.U64();
    }

    // 원소가 적어도 elementBytes인 배열의 개수다. 남은 byte에 들 수 없으면 손상이고 0이다.
    uint32 Count(usize elementBytes) noexcept {
        const uint32 count = archive.U32();
        if (!archive.Fits(count, elementBytes)) {
            corrupt = true;
            return 0;
        }

        return count;
    }

    void Bulk(BulkDataRef& ref) noexcept {
        const uint32 number = archive.U32();
        if (number == NoBulk) {
            return;
        }

        if (number >= bulk_.Size() || bulk_[number].IsEmpty()) {
            corrupt = true;
            return;
        }

        ref = bulk_[number];
    }

    void Layer(VolumeLightmapLayer& layer) noexcept {
        layer.pixelFormat = archive.U8();
        Bulk(layer.data);
    }

    bool Broken() const noexcept {
        return corrupt || archive.Failed();
    }

    StickyArchiveReader archive;
    bool corrupt = false;

private:
    Span<const BulkDataRef> bulk_;
};

void WriteInstance(PartWriter& writer, const LightmapInstanceEntry& entry) noexcept {
    writer.Key(entry.key);
    writer.archive.U32(entry.lod);
    writer.archive.I32(entry.atlas);
    writer.Vector(entry.lightmapCoordinateScaleBias);
    writer.Vector(entry.shadowmapCoordinateScaleBias);
    for (const Vec4& scale : entry.scaleVectors) {
        writer.Vector(scale);
    }

    for (const Vec4& add : entry.addVectors) {
        writer.Vector(add);
    }

    writer.archive.U8(entry.shadowChannelMask);
    writer.Vector(entry.invUniformPenumbraSize);
    writer.Count(entry.irrelevantLights.Size());
    for (const LightBakeKey& light : entry.irrelevantLights) {
        writer.Key(light);
    }
}

Result<void> ReadInstance(PartReader& reader, LightmapInstanceEntry& entry) noexcept {
    reader.Key(entry.key);
    entry.lod = reader.archive.U32();
    entry.atlas = reader.archive.I32();
    reader.Vector(entry.lightmapCoordinateScaleBias);
    reader.Vector(entry.shadowmapCoordinateScaleBias);
    for (Vec4& scale : entry.scaleVectors) {
        reader.Vector(scale);
    }

    for (Vec4& add : entry.addVectors) {
        reader.Vector(add);
    }

    entry.shadowChannelMask = reader.archive.U8();
    reader.Vector(entry.invUniformPenumbraSize);
    const uint32 lights = reader.Count(KeyBytes);
    if (auto sized = entry.irrelevantLights.TryResize(lights); !sized) {
        return sized;
    }

    for (LightBakeKey& light : entry.irrelevantLights) {
        reader.Key(light);
    }

    return Result<void>::Success();
}

void WriteLight(PartWriter& writer, const LightBakeLightEntry& entry) noexcept {
    writer.Key(entry.key);
    writer.archive.I32(entry.shadowMapChannel);
    writer.archive.U8(entry.hasStaticLighting ? uint8{1} : uint8{0});
    for (const double value : entry.depthMap.worldToLight.m) {
        writer.archive.F64(value);
    }

    writer.archive.U32(entry.depthMap.sizeX);
    writer.archive.U32(entry.depthMap.sizeY);
    writer.Bulk(entry.depthMap.depthSamples);
}

void ReadLight(PartReader& reader, LightBakeLightEntry& entry) noexcept {
    reader.Key(entry.key);
    entry.shadowMapChannel = reader.archive.I32();
    const uint8 hasStaticLighting = reader.archive.U8();
    reader.corrupt = reader.corrupt || hasStaticLighting > 1;
    entry.hasStaticLighting = hasStaticLighting != 0;
    for (double& value : entry.depthMap.worldToLight.m) {
        value = reader.archive.F64();
    }

    entry.depthMap.sizeX = reader.archive.U32();
    entry.depthMap.sizeY = reader.archive.U32();
    reader.Bulk(entry.depthMap.depthSamples);
}

void WriteVolume(PartWriter& writer, const VolumeLightmapEntry& entry) noexcept {
    const VolumeLightmapData& data = entry.data;
    writer.archive.Id(entry.levelInstance);
    writer.Vector(data.bounds.min);
    writer.Vector(data.bounds.max);
    writer.Vector(data.indirectionDimensions);
    writer.Layer(data.indirection);
    writer.archive.I32(data.brickSize);
    writer.Vector(data.brickDataDimensions);
    writer.Layer(data.ambientVector);
    for (const VolumeLightmapLayer& layer : data.shCoefficients) {
        writer.Layer(layer);
    }

    writer.Layer(data.skyBentNormal);
    writer.Layer(data.directionalLightShadowing);
    writer.Count(data.subLevelBrickPositions.Size());
    for (const IntVec3& position : data.subLevelBrickPositions) {
        writer.Vector(position);
    }

    writer.Count(data.indirectionOriginalValues.Size());
    for (const uint32 value : data.indirectionOriginalValues) {
        writer.archive.U32(value);
    }
}

Result<void> ReadVolume(PartReader& reader, VolumeLightmapEntry& entry) noexcept {
    VolumeLightmapData& data = entry.data;
    entry.levelInstance = reader.archive.Id();
    reader.Vector(data.bounds.min);
    reader.Vector(data.bounds.max);
    reader.Vector(data.indirectionDimensions);
    reader.Layer(data.indirection);
    data.brickSize = reader.archive.I32();
    reader.Vector(data.brickDataDimensions);
    reader.Layer(data.ambientVector);
    for (VolumeLightmapLayer& layer : data.shCoefficients) {
        reader.Layer(layer);
    }

    reader.Layer(data.skyBentNormal);
    reader.Layer(data.directionalLightShadowing);
    const uint32 positions = reader.Count(IntVectorBytes);
    if (auto sized = data.subLevelBrickPositions.TryResize(positions); !sized) {
        return sized;
    }

    for (IntVec3& position : data.subLevelBrickPositions) {
        reader.Vector(position);
    }

    const uint32 values = reader.Count(sizeof(uint32));
    if (auto sized = data.indirectionOriginalValues.TryResize(values); !sized) {
        return sized;
    }

    for (uint32& value : data.indirectionOriginalValues) {
        value = reader.archive.U32();
    }

    return Result<void>::Success();
}

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 구역 넷을 차례로 읽는다. 읽는 도중의 손상은 구역이 끝날 때 본다(그 앞의 값은 0이라 안전하다).
Result<void> ReadSections(PartReader& reader, LightingPart& out) noexcept {
    const uint32 atlases = reader.Count(AtlasBytes);
    if (auto sized = out.atlases.TryResize(atlases); !sized) {
        return sized;
    }

    for (LightingAtlasTextures& atlas : out.atlases) {
        atlas.hqCoefficients.value = reader.archive.Id();
        atlas.lqCoefficients.value = reader.archive.Id();
        atlas.skyOcclusion.value = reader.archive.Id();
        atlas.staticShadow.value = reader.archive.Id();
    }

    const uint32 instances = reader.Count(InstanceMinimumBytes);
    for (uint32 index = 0; index < instances && !reader.Broken(); ++index) {
        LightmapInstanceEntry entry(out.instances.GetAllocator());
        if (auto read = ReadInstance(reader, entry); !read) {
            return read;
        }

        if (auto pushed = out.instances.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    const uint32 lights = reader.Count(LightMinimumBytes);
    for (uint32 index = 0; index < lights && !reader.Broken(); ++index) {
        LightBakeLightEntry entry;
        ReadLight(reader, entry);
        if (auto pushed = out.lights.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    const uint32 volumes = reader.Count(VolumeMinimumBytes);
    for (uint32 index = 0; index < volumes && !reader.Broken(); ++index) {
        VolumeLightmapEntry entry(out.volumes.GetAllocator());
        if (auto read = ReadVolume(reader, entry); !read) {
            return read;
        }

        if (auto pushed = out.volumes.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return reader.Broken() || !reader.archive.AtEnd() ? Corrupt() : Result<void>::Success();
}

Result<void> Read(Span<const uint8> bytes, Span<const BulkDataRef> bulk,
                  LightingPart& out) noexcept {
    PartReader reader(bytes, bulk);
    if (reader.archive.U32() != Magic) {
        return Corrupt();
    }

    const uint32 version = reader.archive.U32();
    if (reader.archive.Failed()) {
        return Corrupt();
    }

    if (version != LightingPartFormatVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto read = ReadSections(reader, out); !read) {
        return read;
    }

    return static_lighting::LightingTablesValid(out.atlases.Size(), out.instances.View(),
                                                out.lights.View(), out.volumes.View())
               ? Result<void>::Success()
               : Corrupt();
}

void Clear(LightingPart& part) noexcept {
    part.atlases.Clear();
    part.instances.Clear();
    part.lights.Clear();
    part.volumes.Clear();
}

} // namespace lighting_part

Result<void> WriteLightingPart(const LightingPart& part, Span<const BulkDataRef> bulk,
                               Array<uint8>& out) noexcept {
    using namespace lighting_part;
    out.Clear();
    if (!static_lighting::LightingTablesValid(part.atlases.Size(), part.instances.View(),
                                              part.lights.View(), part.volumes.View()) ||
        bulk.Size() >= NoBulk) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 ref가 두 번 있으면 앞의 번호를 쓴다.
    BulkNumbers numbers(out.GetAllocator());
    for (usize index = 0; index < bulk.Size(); ++index) {
        if (auto added = numbers.Insert(bulk[index].bulkId, static_cast<uint32>(index)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    PartWriter writer(out.GetAllocator(), numbers);
    writer.archive.U32(Magic);
    writer.archive.U32(LightingPartFormatVersion);
    writer.Count(part.atlases.Size());
    for (const LightingAtlasTextures& atlas : part.atlases) {
        writer.archive.Id(atlas.hqCoefficients.value);
        writer.archive.Id(atlas.lqCoefficients.value);
        writer.archive.Id(atlas.skyOcclusion.value);
        writer.archive.Id(atlas.staticShadow.value);
    }

    writer.Count(part.instances.Size());
    for (const LightmapInstanceEntry& entry : part.instances) {
        WriteInstance(writer, entry);
    }

    writer.Count(part.lights.Size());
    for (const LightBakeLightEntry& entry : part.lights) {
        WriteLight(writer, entry);
    }

    writer.Count(part.volumes.Size());
    for (const VolumeLightmapEntry& entry : part.volumes) {
        WriteVolume(writer, entry);
    }

    if (writer.archive.Error() != ErrorCode::None) {
        return Result<void>::Failure(writer.archive.Error());
    }

    if (writer.invalid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = writer.archive.TakeBytes();
    return Result<void>::Success();
}

Result<void> ReadLightingPart(Span<const uint8> bytes, Span<const BulkDataRef> bulk,
                              LightingPart& out) noexcept {
    lighting_part::Clear(out);
    auto read = lighting_part::Read(bytes, bulk, out);
    if (!read) {
        lighting_part::Clear(out);
    }

    return read;
}

} // namespace rocks
