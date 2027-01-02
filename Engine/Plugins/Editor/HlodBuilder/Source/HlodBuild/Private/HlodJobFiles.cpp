#include "HlodJobFiles.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Encoding/ByteReader.h>
#include <Platform/Memory.h>

namespace rocks::hlod_job {

namespace {

// 파일은 표시, 판, 내용, 앞 전체의 해시 차례다. 형식을 바꾸면 판을 올린다. 옛 판은 읽지 못하는
// 파일이 되어 그 일을 버린다.
constexpr uint32 JobMagic = 0x4a4f4c48;    // "HLOJ"
constexpr uint32 ResultMagic = 0x524f4c48; // "HLOR"
constexpr uint32 FileVersion = 1;

void WriteGuid(ByteWriter& writer, const Guid& value) noexcept {
    writer.WriteU64LE(value.high);
    writer.WriteU64LE(value.low);
}

Guid ReadGuid(ByteReader& reader) noexcept {
    const uint64 high = reader.ReadU64LE();
    return Guid{high, reader.ReadU64LE()};
}

void WriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU64LE(text.ByteCount());
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

ContentHash HashOf(Span<const uint8> bytes) noexcept {
    ContentHasher hasher;
    hasher.Update(bytes);
    return hasher.Finish();
}

Result<Array<uint8>> Seal(Array<uint8>&& bytes, const ByteWriter& writer) noexcept {
    using Bytes = Result<Array<uint8>>;
    if (writer.Failed()) {
        return Bytes::Failure(writer.Error());
    }

    const ContentHash hash = HashOf(bytes.View());
    if (auto added = bytes.TryAppend(Span<const uint8>(hash.bytes)); !added) {
        return Bytes::Failure(added.Error());
    }

    return Bytes::Success(Move(bytes));
}

// 해시와 판을 보고 내용만 남긴다. 어긋나면 실패한 reader다.
ByteReader Unseal(Span<const uint8> bytes, uint32 magic) noexcept {
    constexpr usize HashBytes = sizeof(ContentHash::bytes);
    ByteReader failed;
    failed.MarkFailed();
    if (bytes.Size() < HashBytes) {
        return failed;
    }

    const Span<const uint8> body = bytes.Slice(0, bytes.Size() - HashBytes);
    ContentHash stored;
    platform::MemoryCopy(stored.bytes, bytes.Data() + body.Size(), HashBytes);
    if (!(HashOf(body) == stored)) {
        return failed;
    }

    ByteReader reader(body);
    return reader.ReadU32LE() == magic && reader.ReadU32LE() == FileVersion ? reader : failed;
}

// 원소의 수를 읽는다. 남은 byte로 담을 수 없는 수면 실패다.
usize ReadCount(ByteReader& reader, usize elementBytes) noexcept {
    const uint64 count = reader.ReadU64LE();
    if (count > reader.Remaining() / elementBytes) {
        reader.MarkFailed();
        return 0;
    }

    return static_cast<usize>(count);
}

Result<void> ReadComponent(ByteReader& reader, HlodOutputComponent& out) noexcept {
    const uint8 shape = reader.ReadU8();
    out.type = ReadGuid(reader);
    const uint8 batching = reader.ReadU8();
    if (shape > static_cast<uint8>(HlodOutputShape::Copy) ||
        batching > static_cast<uint8>(HlodBatching::MeshSections)) {
        reader.MarkFailed();
    }

    out.shape = static_cast<HlodOutputShape>(shape);
    out.batching = static_cast<HlodBatching>(batching);
    out.mesh.value = ReadGuid(reader);
    if (auto resized = out.materials.TryResize(ReadCount(reader, sizeof(Guid))); !resized) {
        return resized;
    }

    for (AssetId& material : out.materials) {
        material.value = ReadGuid(reader);
    }

    if (auto copied = out.settings.TryAppend(reader.Take(ReadCount(reader, 1))); !copied) {
        return copied;
    }

    if (auto resized = out.instances.TryResize(ReadCount(reader, sizeof(Mat4d::m))); !resized) {
        return resized;
    }

    for (Mat4d& instance : out.instances) {
        for (double& value : instance.m) {
            value = reader.ReadF64LE();
        }
    }

    if (auto resized = out.customData.TryResize(ReadCount(reader, sizeof(float))); !resized) {
        return resized;
    }

    for (float& value : out.customData) {
        value = reader.ReadF32LE();
    }

    out.customFloats = reader.ReadLittleEndian<int32>();
    out.randomSeed = reader.ReadLittleEndian<int32>();
    out.forcedLodModel = reader.ReadLittleEndian<int32>();
    out.disallowPolyte = reader.ReadU8() != 0;
    return Result<void>::Success();
}

} // namespace

void WriteComponent(ByteWriter& writer, const HlodOutputComponent& component) noexcept {
    // 칸을 더하면 여기서 컴파일이 깨진다.
    const auto& [shape, type, batching, mesh, materials, settings, instances, customData,
                 customFloats, randomSeed, forcedLodModel, disallowPolyte] = component;
    writer.WriteU8(static_cast<uint8>(shape));
    WriteGuid(writer, type);
    writer.WriteU8(static_cast<uint8>(batching));
    WriteGuid(writer, mesh.value);
    writer.WriteU64LE(materials.Size());
    for (const AssetId& material : materials) {
        WriteGuid(writer, material.value);
    }

    writer.WriteU64LE(settings.Size());
    writer.WriteBytes(settings.View());
    writer.WriteU64LE(instances.Size());
    for (const Mat4d& instance : instances) {
        for (const double value : instance.m) {
            writer.WriteF64LE(value);
        }
    }

    writer.WriteU64LE(customData.Size());
    for (const float value : customData) {
        writer.WriteF32LE(value);
    }

    writer.WriteLittleEndian<int32>(customFloats);
    writer.WriteLittleEndian<int32>(randomSeed);
    writer.WriteLittleEndian<int32>(forcedLodModel);
    writer.WriteU8(disallowPolyte ? 1 : 0);
}

Result<Array<uint8>> WriteJob(Allocator& allocator, const JobRecord& job) noexcept {
    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    writer.WriteU32LE(JobMagic);
    writer.WriteU32LE(FileVersion);
    WriteGuid(writer, job.base);
    WriteGuid(writer, job.publishId);
    writer.WriteU8(job.choice.force ? 1 : 0);
    writer.WriteU64LE(job.choice.cells.Size());
    for (const String& cell : job.choice.cells) {
        WriteText(writer, cell.View());
    }

    writer.WriteU64LE(job.choice.layers.Size());
    for (const AssetId& layer : job.choice.layers) {
        WriteGuid(writer, layer.value);
    }

    return Seal(Move(bytes), writer);
}

Result<JobRecord> ReadJob(Allocator& allocator, Span<const uint8> bytes) noexcept {
    using Out = Result<JobRecord>;
    ByteReader reader = Unseal(bytes, JobMagic);
    JobRecord job(allocator);
    job.base = ReadGuid(reader);
    job.publishId = ReadGuid(reader);
    job.choice.force = reader.ReadU8() != 0;
    const usize cells = ReadCount(reader, sizeof(uint64));
    for (usize index = 0; index < cells && !reader.Failed(); ++index) {
        const Span<const uint8> text = reader.Take(ReadCount(reader, 1));
        const StringView name(reinterpret_cast<const char*>(text.Data()), text.Size());
        if (auto added = job.choice.TryAddCell(name); !added) {
            return Out::Failure(added.Error());
        }
    }

    const usize layers = ReadCount(reader, sizeof(Guid));
    for (usize index = 0; index < layers; ++index) {
        if (auto added = job.choice.TryAddLayer(AssetId{ReadGuid(reader)}); !added) {
            return Out::Failure(added.Error());
        }
    }

    return reader.AtEnd() ? Out::Success(Move(job)) : Out::Failure(ErrorCode::CorruptData);
}

Result<Array<uint8>> WriteResult(Allocator& allocator, const HlodStandInResult& result) noexcept {
    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    writer.WriteU32LE(ResultMagic);
    writer.WriteU32LE(FileVersion);
    WriteGuid(writer, result.sourceCell);
    WriteGuid(writer, result.layer.value);
    writer.WriteBytes(Span<const uint8>(result.key.bytes));
    writer.WriteBytes(Span<const uint8>(result.content.bytes));
    writer.WriteU64LE(result.assets.Size());
    for (const HlodPublishedAsset& asset : result.assets) {
        WriteGuid(writer, asset.id.value);
        WriteGuid(writer, asset.type);
    }

    writer.WriteU64LE(result.components.Size());
    for (const HlodOutputComponent& component : result.components) {
        WriteComponent(writer, component);
    }

    return Seal(Move(bytes), writer);
}

Result<HlodStandInResult> ReadResult(Allocator& allocator, Span<const uint8> bytes) noexcept {
    using Out = Result<HlodStandInResult>;
    ByteReader reader = Unseal(bytes, ResultMagic);
    HlodStandInResult result(allocator);
    result.sourceCell = ReadGuid(reader);
    result.layer.value = ReadGuid(reader);
    (void)reader.ReadInto(Span<uint8>(result.key.bytes));
    (void)reader.ReadInto(Span<uint8>(result.content.bytes));
    if (auto resized = result.assets.TryResize(ReadCount(reader, 2 * sizeof(Guid))); !resized) {
        return Out::Failure(resized.Error());
    }

    for (HlodPublishedAsset& asset : result.assets) {
        asset.id.value = ReadGuid(reader);
        asset.type = ReadGuid(reader);
    }

    const usize components = ReadCount(reader, 2 * sizeof(Guid));
    for (usize index = 0; index < components && !reader.Failed(); ++index) {
        HlodOutputComponent component(allocator);
        if (auto read = ReadComponent(reader, component); !read) {
            return Out::Failure(read.Error());
        }

        if (auto added = result.components.TryPushBack(Move(component)); !added) {
            return Out::Failure(added.Error());
        }
    }

    return reader.AtEnd() ? Out::Success(Move(result)) : Out::Failure(ErrorCode::CorruptData);
}

} // namespace rocks::hlod_job
