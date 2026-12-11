#include <AudioAssets/WaveTableBank.h>

#include <AudioAssets/WaveTableBank.generated.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// WaveTable bank 에셋의 표 만들기·올리기다(Docs/Design/AudioSystem 3.57.47절 f10b).
namespace rocks {

static_assert(static_cast<uint32>(WaveTableBankSampleMode::FixedSampleRate) ==
                  static_cast<uint32>(audio::WaveTableSampleMode::FixedSampleRate),
              "WaveTableBankSampleMode must match audio::WaveTableSampleMode");
static_assert(static_cast<uint32>(WaveTableBankResolution::R8) ==
                      static_cast<uint32>(audio::WaveTableResolution::R8) &&
                  static_cast<uint32>(WaveTableBankResolution::Maximum) ==
                      static_cast<uint32>(audio::WaveTableResolution::Maximum),
              "WaveTableBankResolution must match audio::WaveTableResolution");
static_assert(static_cast<uint32>(WaveTableEntryCurve::SinFull) ==
                      static_cast<uint32>(audio::WaveTableCurve::SinFull) &&
                  static_cast<uint32>(WaveTableEntryCurve::File) ==
                      static_cast<uint32>(audio::WaveTableCurve::File),
              "WaveTableEntryCurve must match audio::WaveTableCurve");
static_assert(static_cast<uint32>(WaveTableEntryBitDepth::Float) ==
                  static_cast<uint32>(audio::WaveTableBitDepth::Float),
              "WaveTableEntryBitDepth must match audio::WaveTableBitDepth");

namespace {

// File 원본 표본 하나의 byte 수(float32 LE)다.
constexpr usize WaveTableSourceSampleBytes = 4;

bool IsBankSettingValid(WaveTableBankSampleMode mode, uint32 rate) noexcept {
    return static_cast<uint32>(mode) <=
               static_cast<uint32>(WaveTableBankSampleMode::FixedSampleRate) &&
           rate >= audio::WaveTableMinSampleRate && rate <= audio::WaveTableMaxSampleRate;
}

uint32 PlaybackRate(WaveTableBankSampleMode mode, uint32 rate) noexcept {
    return mode == WaveTableBankSampleMode::FixedSampleRate ? rate : 0;
}

#if ROCKS_WITH_EDITOR_DATA

// 표는 쿠킹 byte라 결정적 평가를 쓴다(TangentCurve D22 — 에디터 표와 쿠킹 표가 비트로 같다).
float EvaluateTangentCurve(const void* context, float x) noexcept {
    return static_cast<const TangentCurve*>(context)->EvaluateDeterministic(x);
}

float EvaluateIdentity(const void*, float x) noexcept {
    return x;
}

bool IsRatio(float value) noexcept {
    return platform::PlatformMath::IsFinite(value) && value >= 0.0f && value <= 1.0f;
}

// File 원본 bulk 한 채널의 frame 수다(byte 수가 4·sourceChannels의 배수가 아니거나 채널 0이면
// CorruptData).
Result<uint64> FileSourceFrames(const WaveTableFileSource& file, uint64 bytes) noexcept {
    const uint64 frameBytes =
        static_cast<uint64>(WaveTableSourceSampleBytes) * static_cast<uint64>(file.sourceChannels);
    if (file.sourceChannels == 0 || bytes % frameBytes != 0) {
        return Result<uint64>::Failure(ErrorCode::CorruptData);
    }

    return Result<uint64>::Success(bytes / frameBytes);
}

// File 원본 bulk(planar float32 LE)에서 channelIndex mod sourceChannels 채널을 읽어 out에 올린다.
Result<void> ReadFileSource(const WaveTableFileSource& file, SoundBulkReader reader, void* context,
                            Array<float>& out) noexcept {
    if (reader == nullptr || file.source.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = reader(context, file.source);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const Span<const uint8> bytes = read.Value();
    auto frames = FileSourceFrames(file, bytes.Size());
    if (!frames) {
        return Result<void>::Failure(frames.Error());
    }

    const auto count = static_cast<usize>(frames.Value());
    if (auto resized = out.TryResize(count); !resized) {
        return resized;
    }

    if (count > 0) {
        const usize channel = file.channelIndex % file.sourceChannels;
        platform::MemoryCopy(out.Data(),
                             bytes.Data() + channel * count * WaveTableSourceSampleBytes,
                             count * WaveTableSourceSampleBytes);
    }

    for (usize i = 0; i < count; ++i) {
        if (!platform::PlatformMath::IsFinite(out[i])) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

// File 원본 bulk 길이에서 Top·Tail을 덜어낸 구간 표본 수다(읽지 않는다).
Result<uint32> FileRangeSamples(const WaveTableFileSource& file) noexcept {
    // 임포트 전(원본 없음)은 설정 오류가 아니라 준비되지 않음이다.
    if (file.source.IsEmpty()) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    auto frames = FileSourceFrames(file, file.source.rawBytes);
    if (!frames) {
        return Result<uint32>::Failure(frames.Error());
    }

    const uint64 count = frames.Value();
    if (count > NumericLimits<uint32>::Max()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint32>::Success(
        audio::WaveTableFileSourceRange(static_cast<uint32>(count), file.top, file.tail).count);
}

Result<void> BuildEntryTable(const WaveTableBank& bank, const WaveTableBankEntry& entry,
                             uint32 maxFileRange, Allocator& allocator, ObjectRegistry& registry,
                             const ObjectAccessContext& access, SoundBulkReader reader,
                             void* context, audio::WaveTableData& out) noexcept {
    const uint32 curve = static_cast<uint32>(entry.curve);
    if (curve >= audio::WaveTableCurveCount ||
        static_cast<uint32>(entry.bitDepth) >= audio::WaveTableBitDepthCount ||
        !platform::PlatformMath::IsFinite(entry.duration) ||
        entry.duration < MinWaveTableEntryDuration) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool file = entry.curve == WaveTableEntryCurve::File;
    audio::WaveTableSampleCountInput input;
    input.mode = static_cast<audio::WaveTableSampleMode>(bank.sampleMode);
    input.resolution = static_cast<audio::WaveTableResolution>(bank.resolution);
    input.sampleRate = bank.sampleRate;
    input.maxFileRangeSamples = maxFileRange;
    input.file = file;
    input.duration = entry.duration;
    if (file) {
        auto range = FileRangeSamples(entry.file);
        if (!range) {
            return Result<void>::Failure(range.Error());
        }

        input.fileRangeSamples = range.Value();
        input.sourceSampleRate = entry.file.sourceSampleRate;
    }

    auto samples = audio::WaveTableEntrySamples(input);
    if (!samples) {
        return Result<void>::Failure(samples.Error());
    }

    Array<float> table(allocator);
    if (auto resized = table.TryResize(samples.Value()); !resized) {
        return resized;
    }

    float finalValue = 0.0f;
    if (file) {
        const WaveTableFileSource& source = entry.file;
        if (!IsRatio(source.phase) || !IsRatio(source.top) || !IsRatio(source.tail) ||
            !IsRatio(source.fadeIn) || !IsRatio(source.fadeOut)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Array<float> original(allocator);
        if (auto read = ReadFileSource(source, reader, context, original); !read) {
            return read;
        }

        audio::WaveTableFileSettings settings;
        settings.phase = source.phase;
        settings.top = source.top;
        settings.tail = source.tail;
        settings.fadeIn = source.fadeIn;
        settings.fadeOut = source.fadeOut;
        settings.normalize = source.normalize;
        settings.removeOffset = source.removeOffset;
        if (auto built = audio::BuildWaveTableFile(original.View(), settings, bank.bipolar,
                                                   table.View(), finalValue);
            !built) {
            return built;
        }
    } else if (entry.curve == WaveTableEntryCurve::Shared) {
        // 곡선 에셋이 없으면 조용히 경사로 대신하지 않는다(UE는 입력값을 남긴다).
        if (entry.shared.Handle().IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto borrowed = registry.Resolve<FloatCurveAsset>(access, entry.shared.Handle());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto asset = borrowed.Value().Get();
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        audio::WaveTableCurveEvaluator evaluator;
        evaluator.evaluate = &EvaluateTangentCurve;
        evaluator.context = &asset.Value()->curve;
        if (auto built =
                audio::BuildWaveTableCurve(audio::WaveTableCurve::Shared, entry.scalar,
                                           bank.bipolar, evaluator, table.View(), finalValue);
            !built) {
            return built;
        }
    } else {
        // Custom은 평탄화한 사본으로 평가한다(곡선 에셋 참조면 그 곡선).
        TangentCurve flattened(allocator);
        audio::WaveTableCurveEvaluator evaluator;
        if (entry.curve == WaveTableEntryCurve::Custom) {
            if (auto copied = entry.custom.TryFlattenInto(registry, access, flattened); !copied) {
                return copied;
            }

            // 키 없는 인라인 곡선만 UE 기본 키 (0, 0)·(1, 1) = y = x다(빈 곡선 에셋은 Shared처럼
            // 평가한다 — 0).
            const bool inlineEmpty =
                flattened.KeyCount() == 0 && entry.custom.asset.Handle().IsNull();
            evaluator.evaluate = inlineEmpty ? &EvaluateIdentity : &EvaluateTangentCurve;
            evaluator.context = &flattened;
        }

        if (auto built =
                audio::BuildWaveTableCurve(static_cast<audio::WaveTableCurve>(curve), entry.scalar,
                                           bank.bipolar, evaluator, table.View(), finalValue);
            !built) {
            return built;
        }
    }

    return out.Assign(static_cast<audio::WaveTableBitDepth>(entry.bitDepth), table.View(),
                      finalValue);
}

#endif

} // namespace

void WaveTableBank::SetData(WaveTableBankRef data) noexcept {
    loaded_ = Move(data);
    loadedBulk_ = BulkDataRef{};
}

#if ROCKS_WITH_EDITOR_DATA

Result<WaveTableBankRef> BuildWaveTableBankData(const WaveTableBank& bank, Allocator& allocator,
                                                ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                SoundBulkReader reader, void* context) noexcept {
    using Made = Result<WaveTableBankRef>;
    if (!IsBankSettingValid(bank.sampleMode, bank.sampleRate) ||
        bank.entries.Size() > MaxWaveTableBankEntries ||
        static_cast<uint32>(bank.resolution) < static_cast<uint32>(WaveTableBankResolution::R8) ||
        static_cast<uint32>(bank.resolution) >
            static_cast<uint32>(WaveTableBankResolution::Maximum)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // Maximum 해상도는 가장 긴 File 원본 구간을 본다.
    uint32 maxFileRange = 0;
    for (usize index = 0; index < bank.entries.Size(); ++index) {
        const WaveTableBankEntry& entry = bank.entries[index];
        if (entry.curve != WaveTableEntryCurve::File) {
            continue;
        }

        auto range = FileRangeSamples(entry.file);
        if (!range) {
            return Made::Failure(range.Error());
        }

        maxFileRange = range.Value() > maxFileRange ? range.Value() : maxFileRange;
    }

    auto made = SharedPtr<WaveTableBankData>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    WaveTableBankData& data = *made.Value().Get();
    data.sampleMode = static_cast<audio::WaveTableSampleMode>(bank.sampleMode);
    data.sampleRate = PlaybackRate(bank.sampleMode, bank.sampleRate);
    data.bipolar = bank.bipolar;
    if (auto reserved = data.tables.TryReserve(bank.entries.Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    for (usize index = 0; index < bank.entries.Size(); ++index) {
        audio::WaveTableData table(allocator);
        if (auto built = BuildEntryTable(bank, bank.entries[index], maxFileRange, allocator,
                                         registry, access, reader, context, table);
            !built) {
            return Made::Failure(built.Error());
        }

        if (auto pushed = data.tables.TryPushBack(Move(table)); !pushed) {
            return Made::Failure(pushed.Error());
        }
    }

    return Made::Success(WaveTableBankRef(Move(made.Value())));
}

Result<void> WaveTableBank::RebuildTables(Allocator& allocator, ObjectRegistry& registry,
                                          const ObjectAccessContext& access, SoundBulkReader reader,
                                          void* context) noexcept {
    auto built = BuildWaveTableBankData(*this, allocator, registry, access, reader, context);
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    loaded_ = Move(built.Value());
    loadedBulk_ = BulkDataRef{};
    return Result<void>::Success();
}

#endif

Result<void> WaveTableBank::LoadTables(Allocator& allocator, SoundBulkReader reader,
                                       void* context) noexcept {
    if (tables.IsEmpty() || reader == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!IsBankSettingValid(sampleMode, sampleRate)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (loaded_ && loadedBulk_.SameContent(tables) && loadedMode_ == sampleMode &&
        loadedRate_ == sampleRate && loadedBipolar_ == bipolar) {
        return Result<void>::Success();
    }

    auto read = reader(context, tables);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    auto decoded = DecodeWaveTableBankTables(allocator, read.Value(),
                                             static_cast<audio::WaveTableSampleMode>(sampleMode),
                                             PlaybackRate(sampleMode, sampleRate), bipolar);
    if (!decoded) {
        return Result<void>::Failure(decoded.Error());
    }

    loaded_ = Move(decoded.Value());
    loadedBulk_ = tables;
    loadedMode_ = sampleMode;
    loadedRate_ = sampleRate;
    loadedBipolar_ = bipolar;
    return Result<void>::Success();
}

Result<WaveTableBankRef> WaveTableBank::MakeRef() const noexcept {
    if (!loaded_) {
        return Result<WaveTableBankRef>::Failure(ErrorCode::NotReady);
    }

    return Result<WaveTableBankRef>::Success(loaded_);
}

} // namespace rocks
