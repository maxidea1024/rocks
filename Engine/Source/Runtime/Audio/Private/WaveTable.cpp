#include <Audio/WaveTable.h>

#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

namespace rocks::audio {

namespace {

// float 칸 하나에 담는 byte 수다(저장소 단위).
constexpr usize StorageUnitBytes = sizeof(float);

usize StorageUnits(uint32 count, WaveTableBitDepth bitDepth) noexcept {
    const usize bytes = static_cast<usize>(count) * WaveTableSampleBytes(bitDepth);
    return (bytes + StorageUnitBytes - 1) / StorageUnitBytes;
}

} // namespace

int16 WaveTableFloatToPcm16(float value) noexcept {
    // NaN은 0이다(자르기 비교가 모두 거짓 — 정의되지 않은 변환을 막는다).
    if (!(value == value)) {
        return 0;
    }

    const float clamped = value < -1.0f ? -1.0f : (value > 1.0f ? 1.0f : value);
    return static_cast<int16>(clamped * WaveTablePcm16Max);
}

WaveTableData::WaveTableData(Allocator& allocator) noexcept : storage_(allocator) {
}

Result<void> WaveTableData::Assign(WaveTableBitDepth bitDepth, Span<const float> samples,
                                   float finalValue) noexcept {
    if (samples.Size() > MaxWaveTableEntrySamples ||
        !platform::PlatformMath::IsFinite(finalValue)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < samples.Size(); ++i) {
        if (!platform::PlatformMath::IsFinite(samples[i])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const uint32 count = static_cast<uint32>(samples.Size());
    Array<float> next(storage_.GetAllocator());
    if (auto resized = next.TryResize(StorageUnits(count, bitDepth)); !resized) {
        return resized;
    }

    if (bitDepth == WaveTableBitDepth::Pcm16) {
        int16* out = reinterpret_cast<int16*>(next.Data());
        for (uint32 i = 0; i < count; ++i) {
            out[i] = WaveTableFloatToPcm16(samples[i]);
        }
    } else if (count > 0) {
        platform::MemoryCopy(next.Data(), samples.Data(), count * sizeof(float));
    }

    storage_ = Move(next);
    count_ = count;
    bitDepth_ = bitDepth;
    finalValue_ = finalValue;
    return Result<void>::Success();
}

Result<void> WaveTableData::AssignBytes(WaveTableBitDepth bitDepth, Span<const uint8> bytes,
                                        float finalValue) noexcept {
    const usize sampleBytes = WaveTableSampleBytes(bitDepth);
    if (bytes.Size() % sampleBytes != 0 || bytes.Size() / sampleBytes > MaxWaveTableEntrySamples ||
        !platform::PlatformMath::IsFinite(finalValue)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 count = static_cast<uint32>(bytes.Size() / sampleBytes);
    Array<float> next(storage_.GetAllocator());
    if (auto resized = next.TryResize(StorageUnits(count, bitDepth)); !resized) {
        return resized;
    }

    if (count > 0) {
        platform::MemoryCopy(next.Data(), bytes.Data(), bytes.Size());
    }

    storage_ = Move(next);
    count_ = count;
    bitDepth_ = bitDepth;
    finalValue_ = finalValue;
    return Result<void>::Success();
}

WaveTableView WaveTableData::View() const noexcept {
    WaveTableView view;
    view.data = storage_.Data();
    view.count = count_;
    view.bitDepth = bitDepth_;
    view.finalValue = finalValue_;
    return view;
}

Span<const uint8> WaveTableData::Bytes() const noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(storage_.Data()),
                             static_cast<usize>(count_) * WaveTableSampleBytes(bitDepth_));
}

} // namespace rocks::audio
