#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>
#include <MaterialCook/MaterialShaderBundleRecord.h>
#include <MaterialCook/MaterialTranslationNugget.h>

// 셰이더 묶음 Record 부호화다(Docs/Design/MaterialSystem 12.8절 MS3d3 9단계).
namespace rocks {

namespace {

constexpr uint8 RecordLastQuality = static_cast<uint8>(material::MaterialQualityLevel::None);
// 부호화한 원소의 최소 byte다(상한 — 손상된 수가 큰 할당을 일으키지 않게).
constexpr usize RecordCountBytes = sizeof(uint32);
constexpr usize RecordEntryBytes = RecordCountBytes + 1 + RecordCountBytes;
constexpr usize RecordSetBytes = Sha256Digest::Bytes * 2 + RecordCountBytes + RecordCountBytes;

Result<void> RecordWriteCount(ByteWriter& writer, usize count) noexcept {
    if (count > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    writer.WriteLittleEndian<uint32>(static_cast<uint32>(count));
    return Result<void>::Success();
}

Result<void> RecordWriteText(ByteWriter& writer, Span<const uint8> bytes) noexcept {
    if (auto counted = RecordWriteCount(writer, bytes.Size()); !counted) {
        return counted;
    }

    writer.WriteBytes(bytes);
    return Result<void>::Success();
}

bool RecordReadCount(ByteReader& reader, usize minimumElementBytes, uint32& count) noexcept {
    count = reader.ReadLittleEndian<uint32>();
    return !reader.Failed() && count <= reader.Remaining() / minimumElementBytes;
}

Span<const uint8> RecordTextBytes(const String& text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

Result<Sha256Digest> MaterialShaderBundleKey(Guid projectGeneration, AssetId asset,
                                             const Sha256Digest& cookKey) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, MaterialShaderBundleNuggetId, projectGeneration);
    writer.WriteU32(MaterialShaderBundleRecordVersion);
    writer.WriteGuid(asset.value);
    writer.WriteDigest(cookKey);
    return writer.Finish();
}

Result<void> WriteMaterialShaderBundleRecord(const MaterialShaderBundleRecord& record,
                                             Array<NuggetValue>& out) noexcept {
    out.Clear();
    for (uint32 index = 0; index < MaterialShaderBundleRecordParts; ++index) {
        NuggetValue part(out.GetAllocator());
        part.id = index;
        ByteWriter writer(part.bytes);
        if (index == 0) {
            writer.WriteLittleEndian<uint32>(MaterialShaderBundleRecordVersion);
            if (auto counted = RecordWriteCount(writer, record.entries.Size()); !counted) {
                return counted;
            }

            for (const MaterialShaderBundleEntry& entry : record.entries) {
                if (auto text = RecordWriteText(writer, RecordTextBytes(entry.formatId)); !text) {
                    return text;
                }

                writer.WriteU8(static_cast<uint8>(entry.quality));
                writer.WriteLittleEndian<uint32>(entry.set);
            }

            if (auto counted = RecordWriteCount(writer, record.vertexInputTypes.Size()); !counted) {
                return counted;
            }

            for (uint32 type : record.vertexInputTypes) {
                writer.WriteLittleEndian<uint32>(type);
            }
        } else {
            if (auto counted = RecordWriteCount(writer, record.sets.Size()); !counted) {
                return counted;
            }

            for (const MaterialShaderSetData& set : record.sets) {
                writer.WriteBytes(Span<const uint8>(set.shaderSetId.bytes, Sha256Digest::Bytes));
                writer.WriteBytes(
                    Span<const uint8>(set.layoutSignature.bytes, Sha256Digest::Bytes));
                if (auto text = RecordWriteText(writer, RecordTextBytes(set.source)); !text) {
                    return text;
                }

                if (auto bytes = RecordWriteText(writer, set.traits.View()); !bytes) {
                    return bytes;
                }
            }
        }

        if (auto status = writer.Status(); !status) {
            return status;
        }

        if (auto pushed = out.TryPushBack(Move(part)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadMaterialShaderBundleRecord(Span<const NuggetValue> parts,
                                            MaterialShaderBundleRecord& out) noexcept {
    const auto corrupt = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    out.sets.Clear();
    out.entries.Clear();
    out.vertexInputTypes.Clear();
    if (parts.Size() != MaterialShaderBundleRecordParts || parts[0].id != 0 || parts[1].id != 1) {
        return corrupt();
    }

    // part 1 — 집합(먼저 읽어 대상의 집합 번호를 검사한다).
    {
        ByteReader reader(parts[1].bytes.View());
        uint32 count = 0;
        if (!RecordReadCount(reader, RecordSetBytes, count)) {
            return corrupt();
        }

        for (uint32 at = 0; at < count; ++at) {
            MaterialShaderSetData set(out.sets.GetAllocator());
            if (!reader.ReadInto(Span<uint8>(set.shaderSetId.bytes, Sha256Digest::Bytes)) ||
                !reader.ReadInto(Span<uint8>(set.layoutSignature.bytes, Sha256Digest::Bytes))) {
                return corrupt();
            }

            const uint32 sourceBytes = reader.ReadLittleEndian<uint32>();
            const Span<const uint8> source = reader.Take(sourceBytes);
            const uint32 traitBytes = reader.ReadLittleEndian<uint32>();
            const Span<const uint8> traits = reader.Take(traitBytes);
            if (reader.Failed()) {
                return corrupt();
            }

            if (auto assigned = set.source.TryAssign(
                    StringView(reinterpret_cast<const char*>(source.Data()), source.Size()));
                !assigned) {
                return assigned;
            }

            if (auto copied = set.traits.TryAppend(traits); !copied) {
                return copied;
            }

            // 집합 id는 내용의 hash다(맞지 않으면 손상 — 엉뚱한 원문으로 컴파일하지 않게).
            if (!(MaterialShaderSetIdOf(set.source.View(), set.layoutSignature,
                                        set.traits.View()) == set.shaderSetId)) {
                return corrupt();
            }

            if (auto pushed = out.sets.TryPushBack(Move(set)); !pushed) {
                return pushed;
            }
        }

        if (reader.Remaining() != 0) {
            return corrupt();
        }
    }

    ByteReader reader(parts[0].bytes.View());
    uint32 count = 0;
    if (reader.ReadLittleEndian<uint32>() != MaterialShaderBundleRecordVersion ||
        !RecordReadCount(reader, RecordEntryBytes, count)) {
        return corrupt();
    }

    for (uint32 at = 0; at < count; ++at) {
        MaterialShaderBundleEntry entry(out.entries.GetAllocator());
        const uint32 idBytes = reader.ReadLittleEndian<uint32>();
        const Span<const uint8> id = reader.Take(idBytes);
        const uint8 quality = reader.ReadU8();
        entry.set = reader.ReadLittleEndian<uint32>();
        if (reader.Failed() || quality > RecordLastQuality || entry.set >= out.sets.Size()) {
            return corrupt();
        }

        entry.quality = static_cast<material::MaterialQualityLevel>(quality);
        if (auto assigned = entry.formatId.TryAssign(
                StringView(reinterpret_cast<const char*>(id.Data()), id.Size()));
            !assigned) {
            return assigned;
        }

        if (auto pushed = out.entries.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    if (!RecordReadCount(reader, RecordCountBytes, count)) {
        return corrupt();
    }

    for (uint32 at = 0; at < count; ++at) {
        const uint32 type = reader.ReadLittleEndian<uint32>();
        if (reader.Failed()) {
            return corrupt();
        }

        if (auto pushed = out.vertexInputTypes.TryPushBack(type); !pushed) {
            return pushed;
        }
    }

    return reader.Remaining() == 0 ? Result<void>::Success() : corrupt();
}

} // namespace rocks
