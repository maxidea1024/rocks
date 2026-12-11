#include <AudioAssets/WaveTableBankData.h>

#include <AudioAssets/WaveTableBankTypes.h>
#include <Base/Endian.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// WaveTable bank 실행 데이터의 tables bulk 쓰기·읽기다(Docs/Design/AudioSystem 3.57.47절 f10b).
namespace rocks {

namespace {

// 표본 byte는 메모리 그대로 옮긴다(표본 형식이 little-endian이다).
static_assert(IsLittleEndian, "WaveTable bank tables copy little-endian sample bytes as is");

constexpr usize TablesHeaderBytes = 12;
// 표 머리: 비트 깊이(u8)·0 세 byte·표본 수(u32)·finalValue(f32).
constexpr usize TableHeaderBytes = 12;
constexpr usize TableAlignBytes = 4;
constexpr usize HeaderCountOffset = 8;
constexpr usize HeaderVersionOffset = 4;
constexpr usize TableCountOffset = 4;
constexpr usize TableFinalOffset = 8;

usize AlignTable(usize bytes) noexcept {
    return (bytes + TableAlignBytes - 1) / TableAlignBytes * TableAlignBytes;
}

void StoreFloat(uint8* at, float value) noexcept {
    uint32 raw = 0;
    platform::MemoryCopy(&raw, &value, sizeof(raw));
    StoreLittleEndian<uint32>(at, raw);
}

float LoadFloat(const uint8* at) noexcept {
    const uint32 raw = LoadLittleEndian<uint32>(at);
    float value = 0.0f;
    platform::MemoryCopy(&value, &raw, sizeof(value));
    return value;
}

} // namespace

Result<void> EncodeWaveTableBankTables(const WaveTableBankData& data, Array<uint8>& out) noexcept {
    usize total = TablesHeaderBytes;
    for (const audio::WaveTableData& table : data.tables) {
        total += TableHeaderBytes + AlignTable(table.Bytes().Size());
    }

    Array<uint8> bytes(out.GetAllocator());
    if (auto resized = bytes.TryResize(total); !resized) {
        return resized;
    }

    uint8* at = bytes.Data();
    for (usize i = 0; i < total; ++i) {
        at[i] = 0;
    }

    StoreLittleEndian<uint32>(at, WaveTableBankTablesMagic);
    StoreLittleEndian<uint32>(at + HeaderVersionOffset, WaveTableBankTablesVersion);
    StoreLittleEndian<uint32>(at + HeaderCountOffset, data.Count());
    usize offset = TablesHeaderBytes;
    for (const audio::WaveTableData& table : data.tables) {
        at[offset] = static_cast<uint8>(table.BitDepth());
        StoreLittleEndian<uint32>(at + offset + TableCountOffset, table.Count());
        StoreFloat(at + offset + TableFinalOffset, table.FinalValue());
        offset += TableHeaderBytes;
        const Span<const uint8> samples = table.Bytes();
        if (!samples.IsEmpty()) {
            platform::MemoryCopy(at + offset, samples.Data(), samples.Size());
        }

        offset += AlignTable(samples.Size());
    }

    out = Move(bytes);
    return Result<void>::Success();
}

Result<WaveTableBankRef> DecodeWaveTableBankTables(Allocator& allocator, Span<const uint8> bytes,
                                                   audio::WaveTableSampleMode sampleMode,
                                                   uint32 sampleRate, bool bipolar) noexcept {
    using Made = Result<WaveTableBankRef>;
    if (bytes.Size() < TablesHeaderBytes ||
        LoadLittleEndian<uint32>(bytes.Data()) != WaveTableBankTablesMagic ||
        LoadLittleEndian<uint32>(bytes.Data() + HeaderVersionOffset) !=
            WaveTableBankTablesVersion) {
        return Made::Failure(ErrorCode::CorruptData);
    }

    const uint32 count = LoadLittleEndian<uint32>(bytes.Data() + HeaderCountOffset);
    if (count > MaxWaveTableBankEntries) {
        return Made::Failure(ErrorCode::CorruptData);
    }

    auto made = SharedPtr<WaveTableBankData>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    WaveTableBankData& data = *made.Value().Get();
    data.sampleMode = sampleMode;
    data.sampleRate = sampleRate;
    data.bipolar = bipolar;
    if (auto reserved = data.tables.TryReserve(count); !reserved) {
        return Made::Failure(reserved.Error());
    }

    usize offset = TablesHeaderBytes;
    for (uint32 index = 0; index < count; ++index) {
        if (bytes.Size() - offset < TableHeaderBytes) {
            return Made::Failure(ErrorCode::CorruptData);
        }

        const uint8* head = bytes.Data() + offset;
        const uint8 depth = head[0];
        if (depth >= audio::WaveTableBitDepthCount || head[1] != 0 || head[2] != 0 ||
            head[3] != 0) {
            return Made::Failure(ErrorCode::CorruptData);
        }

        const auto bitDepth = static_cast<audio::WaveTableBitDepth>(depth);
        const uint32 samples = LoadLittleEndian<uint32>(head + TableCountOffset);
        const float finalValue = LoadFloat(head + TableFinalOffset);
        // 표본 0개 표는 빌드가 만들지 않는다(f10c 리뷰 — 손상으로 본다).
        if (samples == 0 || samples > audio::MaxWaveTableEntrySamples ||
            !platform::PlatformMath::IsFinite(finalValue)) {
            return Made::Failure(ErrorCode::CorruptData);
        }

        offset += TableHeaderBytes;
        const usize sampleBytes =
            static_cast<usize>(samples) * audio::WaveTableSampleBytes(bitDepth);
        if (bytes.Size() - offset < AlignTable(sampleBytes)) {
            return Made::Failure(ErrorCode::CorruptData);
        }

        const Span<const uint8> body(bytes.Data() + offset, sampleBytes);
        if (bitDepth == audio::WaveTableBitDepth::Float) {
            for (usize at = 0; at < samples; ++at) {
                if (!platform::PlatformMath::IsFinite(
                        LoadFloat(body.Data() + at * sizeof(float)))) {
                    return Made::Failure(ErrorCode::CorruptData);
                }
            }
        }

        audio::WaveTableData table(allocator);
        if (auto assigned = table.AssignBytes(bitDepth, body, finalValue); !assigned) {
            return Made::Failure(assigned.Error() == ErrorCode::OutOfMemory
                                     ? ErrorCode::OutOfMemory
                                     : ErrorCode::CorruptData);
        }

        if (auto pushed = data.tables.TryPushBack(Move(table)); !pushed) {
            return Made::Failure(pushed.Error());
        }

        // 정렬 padding은 encode가 0으로 쓴다.
        for (usize at = offset + sampleBytes; at < offset + AlignTable(sampleBytes); ++at) {
            if (bytes[at] != 0) {
                return Made::Failure(ErrorCode::CorruptData);
            }
        }

        offset += AlignTable(sampleBytes);
    }

    if (offset != bytes.Size()) {
        return Made::Failure(ErrorCode::CorruptData);
    }

    return Made::Success(WaveTableBankRef(Move(made.Value())));
}

} // namespace rocks
