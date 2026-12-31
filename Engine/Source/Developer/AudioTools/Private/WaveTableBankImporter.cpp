#include "SourceAudioImport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <AudioTools/SourceAudio.h>
#include <AudioTools/WaveTableBankImporter.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>

// WaveTable bank File entry 원본 임포터다(Docs/Design/AudioSystem 3.57.47절 f10c).
namespace rocks {

namespace {

constexpr Guid WaveTableBankImporterId{0x6a1f4c93e2b74d05ull, 0x9c3e58b1a7d04f62ull};

// float32 LE 표본 하나의 byte 수와 byte 자리다.
constexpr usize BankImportSampleBytes = 4;
constexpr uint32 BankImportShift1 = 8;
constexpr uint32 BankImportShift2 = 16;
constexpr uint32 BankImportShift3 = 24;
// 10진 색인 숫자다.
constexpr uint32 BankImportDecimalBase = 10;

// 푼 원본 하나의 쓸 값이다.
struct PendingBankEntry {
    explicit PendingBankEntry(Allocator& allocator) noexcept : raw(allocator) {
    }

    uint32 index = 0;
    uint32 channels = 0;
    uint32 sampleRate = 0;
    Array<uint8> raw;
};

// `entry:<n>`의 n을 읽는다(10진·앞 0 없음·< MaxWaveTableBankEntries). 규칙 밖이면 false다.
bool ParseEntryRole(StringView role, uint32& index) noexcept {
    if (!role.StartsWith(WaveTableBankEntryRolePrefix)) {
        return false;
    }

    const usize prefix = WaveTableBankEntryRolePrefix.ByteCount();
    const StringView digits = role.SliceBytes(prefix, role.ByteCount() - prefix);
    if (digits.IsEmpty() || (digits.ByteCount() > 1 && digits.Data()[0] == '0')) {
        return false;
    }

    uint32 value = 0;
    for (const char digit : digits) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        value = value * BankImportDecimalBase + static_cast<uint32>(digit - '0');
        if (value >= MaxWaveTableBankEntries) {
            return false;
        }
    }

    index = value;
    return true;
}

void WriteBankSample(uint8* out, float value) noexcept {
    uint32 raw = 0;
    platform::MemoryCopy(&raw, &value, sizeof(raw));
    out[0] = static_cast<uint8>(raw);
    out[1] = static_cast<uint8>(raw >> BankImportShift1);
    out[2] = static_cast<uint8>(raw >> BankImportShift2);
    out[3] = static_cast<uint8>(raw >> BankImportShift3);
}

// 원본 하나를 풀어 모든 채널(파일 순서)을 planar로 pending.raw에 쓴다(채널 고르기는 표 만들기).
Result<void> DecodeBankEntry(AssetImportContext& context, const AssetImportSource& source,
                             Allocator& allocator, PendingBankEntry& pending) noexcept {
    audio_import::SourceKind kind = audio_import::SourceKind::Unknown;
    audio::DecodedSourceAudio decoded(allocator);
    if (auto decodedSource = audio_import::DecodeImportSource(context, source, decoded, kind);
        !decodedSource) {
        return decodedSource;
    }

    const uint32 channels = decoded.ChannelCount();
    const uint64 frames64 = decoded.FrameCount();
    if (channels == 0 || frames64 == 0) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    if (frames64 > NumericLimits<uint32>::Max()) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, frames64);
    }

    const uint32 frames = static_cast<uint32>(frames64);
    const usize channelBytes = static_cast<usize>(frames) * BankImportSampleBytes;
    if (!pending.raw.TryResize(channelBytes * channels)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 유한하지 않은 float 표본은 디코더가 이미 막았다(InvalidSource·CorruptData).
    for (uint32 channel = 0; channel < channels; ++channel) {
        const float* samples = decoded.Channel(channel);
        uint8* out = pending.raw.Data() + channel * channelBytes;
        for (uint32 frame = 0; frame < frames; ++frame) {
            WriteBankSample(out + static_cast<usize>(frame) * BankImportSampleBytes,
                            samples[frame]);
        }
    }

    pending.channels = channels;
    pending.sampleRate = decoded.SampleRate();
    if (decoded.PrimingUnknown()) {
        if (auto warned = context.Warn(AssetDiagnosticCode::SourcePrimingUnknown,
                                       static_cast<uint64>(decoded.Codec()));
            !warned) {
            return warned;
        }
    }

    if (decoded.IgnoredChunks() != 0) {
        return context.Warn(AssetDiagnosticCode::IgnoredSourceChunks, decoded.IgnoredChunks());
    }

    return Result<void>::Success();
}

} // namespace

WaveTableBankImporter::WaveTableBankImporter() noexcept {
    info_.id = WaveTableBankImporterId;
    info_.name = WaveTableBankImporterName;
    info_.version = WaveTableBankImporterVersion;
    info_.outputType = TypeIdOf<WaveTableBank>();
    info_.rolePrefixes = Span<const StringView>(prefixes_);
    info_.variableSourcesOnly = true;
}

Result<void> WaveTableBankImporter::Import(AssetImportContext& context) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const Span<const AssetImportSource> sources = context.Sources();
    if (sources.IsEmpty()) {
        return context.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument,
                            0);
    }

    Array<uint32> indices(allocator);
    if (!indices.TryResize(sources.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < sources.Size(); ++at) {
        if (!ParseEntryRole(sources[at].role, indices[at])) {
            return context.Fail(AssetDiagnosticCode::InvalidImportOption,
                                ErrorCode::InvalidArgument, at);
        }
    }

    // 모두 먼저 푼다 — 하나라도 실패하면 bank를 건드리지 않는다.
    Array<PendingBankEntry> pending(allocator);
    if (!pending.TryReserve(sources.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < sources.Size(); ++at) {
        (void)pending.TryPushBack(PendingBankEntry(allocator));
        PendingBankEntry& entry = pending[pending.Size() - 1];
        entry.index = indices[at];
        if (auto decoded = DecodeBankEntry(context, sources[at], allocator, entry); !decoded) {
            return decoded;
        }
    }

    auto made = context.Output({}, info_.outputType);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ObjectHandle main = made.Value();
    Array<BulkDataRef> bulks(allocator);
    if (!bulks.TryReserve(pending.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (PendingBankEntry& entry : pending) {
        auto bulk = context.AddBulk(main, Move(entry.raw));
        if (!bulk) {
            return Result<void>::Failure(bulk.Error());
        }

        (void)bulks.TryPushBack(bulk.Value());
    }

    auto borrowed = context.Registry().ResolveForWrite<WaveTableBank>(context.Access(), main);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    WaveTableBank& bank = *value.Value();
    const usize existing = bank.entries.Size();
    for (usize at = 0; at < pending.Size(); ++at) {
        const PendingBankEntry& entry = pending[at];
        while (bank.entries.Size() <= entry.index) {
            if (auto added = context.Registry().AddElement(context.Access(), main, bank.entries);
                !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        WaveTableBankEntry& target = bank.entries[entry.index];
        // 새로 더한 entry만 File로 둔다(기존 entry의 curve는 사용자 설정).
        if (entry.index >= existing) {
            target.curve = WaveTableEntryCurve::File;
        }

        target.file.source = bulks[at];
        target.file.sourceChannels = entry.channels;
        target.file.sourceSampleRate = entry.sampleRate;
    }

    return Result<void>::Success();
}

Result<void> RegisterWaveTableBankImporter(void* state, AssetImporterTable& table,
                                           Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    auto registered = table.Register(*static_cast<WaveTableBankImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    (void)tokens.TryPushBack(Move(registered.Value()));
    return Result<void>::Success();
}

} // namespace rocks
