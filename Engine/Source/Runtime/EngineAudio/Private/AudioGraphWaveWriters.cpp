#include "AudioDeviceContext.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

// SoundGraph Wave Writer의 엔진 쪽이다(Docs/Design/AudioSystem 3.57.44절 f7f). 장치에 쓰기 칸
// 공급자 하나를 두고 노드마다 쓰기 칸(표본 링·사건 링)을 잡아 준다. 묶음마다 사건 표지까지 표본을
// 열린 파일에 쓰고 사건(Open·Close)을 적용한 뒤 남은 표본을 쓰고 헤더 크기를 고친다. 파일은
// `<폴더>/<prefix>_<n>.wav`(float32)다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioGraphWaveWriters{"AudioGraphWaveWriters"};
// 기본 저장 폴더다(UE AudioCaptureDir — ProjectSavedDir()/AudioCaptures).
constexpr StringView DefaultGraphCaptureDirectory = "Saved/AudioCaptures";
// prefix가 비었을 때 쓰는 이름이다(UE Filename Prefix 기본값).
constexpr StringView DefaultGraphWavePrefix = "Output";
constexpr StringView GraphWaveExtension = ".wav";
// 쓰기 칸 링 길이(초)다 — 제어 묶음 사이 표본을 넉넉히 담는다.
constexpr uint32 GraphWaveRingSeconds = 1;
constexpr uint32 MaxGraphWaveChannels = 8;
// 한 번에 링에서 꺼내는 frame 수다(scratch = 채널 평면 + 교차).
constexpr uint32 GraphWaveChunkFrames = 1024;
constexpr usize GraphWaveScratchSamples = 2 * GraphWaveChunkFrames * MaxGraphWaveChannels;
// 파일 경로 builder의 인라인 byte 수다.
constexpr usize GraphWavePathInlineBytes = 512;
constexpr char AsciiCaseOffset = 'a' - 'A';

char UpperAscii(char value) noexcept {
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - AsciiCaseOffset) : value;
}

bool SameAsciiNoCase(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < left.ByteCount(); ++index) {
        if (UpperAscii(left.Data()[index]) != UpperAscii(right.Data()[index])) {
            return false;
        }
    }

    return true;
}

// 파일 이름에 쓸 수 없는 byte(경로 구분자·Windows 예약 문자·제어 문자)다.
bool IsUnsafeFileNameByte(char value) noexcept {
    const auto byte = static_cast<uint8>(value);
    constexpr uint8 FirstPrintable = 0x20;
    constexpr uint8 Delete = 0x7F;
    return byte < FirstPrintable || byte == Delete || value == '/' || value == '\\' ||
           value == ':' || value == '*' || value == '?' || value == '"' || value == '<' ||
           value == '>' || value == '|';
}

// 폴더 항목 이름이 `<prefix>_<n>.wav`(대소문자 무시)면 n을 돌려준다(아니면 0).
uint32 NumberedWaveIndex(StringView name, StringView prefix) noexcept {
    if (name.ByteCount() <= prefix.ByteCount() + 1 + GraphWaveExtension.ByteCount() ||
        !SameAsciiNoCase(name.SliceBytes(0, prefix.ByteCount()), prefix) ||
        name.Data()[prefix.ByteCount()] != '_' ||
        !SameAsciiNoCase(name.SliceBytes(name.ByteCount() - GraphWaveExtension.ByteCount(),
                                         GraphWaveExtension.ByteCount()),
                         GraphWaveExtension)) {
        return 0;
    }

    const StringView digits =
        name.SliceBytes(prefix.ByteCount() + 1,
                        name.ByteCount() - prefix.ByteCount() - 1 - GraphWaveExtension.ByteCount());
    uint64 value = 0;
    for (const char digit : digits) {
        if (digit < '0' || digit > '9') {
            return 0;
        }

        value = value * 10 + static_cast<uint64>(digit - '0');
        if (value > NumericLimits<uint32>::Max() - 1) {
            return 0;
        }
    }

    return static_cast<uint32>(value);
}

struct NumberScan {
    StringView prefix;
    uint32 highest = 0;
};

bool VisitNumberedWave(const platform::DirectoryEntry& entry, void* context) noexcept {
    NumberScan& scan = *static_cast<NumberScan*>(context);
    const uint32 index = NumberedWaveIndex(StringView(entry.name, entry.nameBytes), scan.prefix);
    scan.highest = index > scan.highest ? index : scan.highest;
    return true;
}

} // namespace

Result<soundgraph::SoundGraphWaveWriterLink*>
GraphWaveWriterHost::Acquire(uint32 channels, uint32 sampleRate) noexcept {
    using Acquired = Result<soundgraph::SoundGraphWaveWriterLink*>;
    if (device == nullptr) {
        return Acquired::Failure(ErrorCode::ShuttingDown);
    }

    return device->AcquireGraphWaveWriter(channels, sampleRate);
}

void GraphWaveWriterHost::Release(soundgraph::SoundGraphWaveWriterLink* link) noexcept {
    if (device != nullptr) {
        device->ReleaseGraphWaveWriter(link);
    }
}

Result<void> AudioDeviceContext::InitializeGraphWaveWriters(StringView directory) noexcept {
    auto host = SharedPtr<GraphWaveWriterHost>::TryMake(allocator_);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    if (auto assigned = graphCaptureDirectory_.TryAssign(
            directory.IsEmpty() ? DefaultGraphCaptureDirectory : directory);
        !assigned) {
        return assigned;
    }

    if (!graphWaveScratch_.TryResize(GraphWaveScratchSamples)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host.Value()->device = this;
    graphWaveHost_ = Move(host.Value());
    return Result<void>::Success();
}

void AudioDeviceContext::DetachGraphWaveWriters() noexcept {
    if (graphWaveHost_) {
        graphWaveHost_->device = nullptr;
    }

    // 남은 표본을 쓰고 파일을 닫는다(이 뒤로 노드는 칸을 놓지 않는다 — 칸은 장부와 함께 사라진다).
    CollectGraphWaveWriters();
    for (GraphWaveEntry& entry : graphWaves_) {
        if (entry.file && entry.file->IsOpen()) {
            if (auto closed = entry.file->Close(); !closed) {
                ++graphWaveFailures_;
            }
        }
    }

    graphWaves_.Clear();
}

Result<soundgraph::SoundGraphWaveWriterLink*>
AudioDeviceContext::AcquireGraphWaveWriter(uint32 channels, uint32 sampleRate) noexcept {
    using Acquired = Result<soundgraph::SoundGraphWaveWriterLink*>;
    if (channels == 0 || channels > MaxGraphWaveChannels || sampleRate == 0) {
        return Acquired::Failure(ErrorCode::InvalidArgument);
    }

    auto ring = audio::AudioSignalPatchRing::TryCreate(allocator_, channels,
                                                       sampleRate * GraphWaveRingSeconds);
    auto link = UniquePtr<soundgraph::SoundGraphWaveWriterLink>::TryMake(allocator_);
    auto file = UniquePtr<audio::WavFloatFileWriter>::TryMake(allocator_);
    if (!ring || !link || !file) {
        return Acquired::Failure(ErrorCode::OutOfMemory);
    }

    usize slot = graphWaves_.Size();
    for (usize index = 0; index < graphWaves_.Size(); ++index) {
        if (!graphWaves_[index].link) {
            slot = index;
            break;
        }
    }

    if (slot == graphWaves_.Size() && !graphWaves_.TryPushBack(GraphWaveEntry{})) {
        return Acquired::Failure(ErrorCode::OutOfMemory);
    }

    GraphWaveEntry& entry = graphWaves_[slot];
    entry = GraphWaveEntry{};
    link.Value()->ring = ring.Value().Get();
    entry.ring = Move(ring.Value());
    entry.link = Move(link.Value());
    entry.file = Move(file.Value());
    entry.channels = channels;
    entry.sampleRate = sampleRate;
    return Acquired::Success(entry.link.Get());
}

void AudioDeviceContext::ReleaseGraphWaveWriter(
    soundgraph::SoundGraphWaveWriterLink* link) noexcept {
    for (GraphWaveEntry& entry : graphWaves_) {
        if (entry.link.Get() == link) {
            entry.released = true;
            return;
        }
    }

    // 장부에 없는 칸은 계약 위반이다(크게 알린다).
    Log::Error(LogAudioGraphWaveWriters, "Sound graph wave writer link was not acquired here");
}

void AudioDeviceContext::CollectGraphWaveWriters() noexcept {
    for (GraphWaveEntry& entry : graphWaves_) {
        if (!entry.link) {
            continue;
        }

        // 표본 수를 먼저 본 뒤 사건을 본다: 보이지 않는 사건의 표지는 그때 본 표본 수 이상이다.
        for (;;) {
            const uint32 available = entry.ring->AvailableFrames();
            soundgraph::SoundGraphWaveEvent event;
            if (!soundgraph::TryPopSoundGraphWaveEvent(*entry.link, event)) {
                DrainGraphWave(entry, available);
                break;
            }

            DrainGraphWave(entry, event.frameMark - entry.framesRead);
            ApplyGraphWaveEvent(entry, event);
        }

        if (entry.file->IsOpen()) {
            if (auto updated = entry.file->UpdateHeader(); !updated) {
                FailGraphWave(entry, "updated", updated.Error());
            }
        }

        if (entry.released) {
            if (auto closed = entry.file->Close(); !closed) {
                FailGraphWave(entry, "closed", closed.Error());
            }

            graphWaveDroppedRetired_ += entry.ring->Dropped();
            entry = GraphWaveEntry{};
        }
    }
}

void AudioDeviceContext::DrainGraphWave(GraphWaveEntry& entry, uint64 frames) noexcept {
    const uint32 channels = entry.channels;
    float* planar = graphWaveScratch_.Data();
    float* interleaved = planar + static_cast<usize>(GraphWaveChunkFrames) * channels;
    float* targets[MaxGraphWaveChannels] = {};
    for (uint32 channel = 0; channel < channels; ++channel) {
        targets[channel] = planar + static_cast<usize>(channel) * GraphWaveChunkFrames;
    }

    while (frames != 0) {
        const uint32 want =
            frames < GraphWaveChunkFrames ? static_cast<uint32>(frames) : GraphWaveChunkFrames;
        const uint32 got = entry.ring->Read(targets, channels, want);
        if (got == 0) {
            // 표지가 링보다 앞선다(계약 위반 — 노드는 넣은 frame만 센다).
            Log::Error(LogAudioGraphWaveWriters,
                       "Sound graph wave writer ring is missing {Frames} marked frames", frames);
            entry.framesRead += frames;
            return;
        }

        entry.framesRead += got;
        frames -= got;
        if (!entry.file->IsOpen()) {
            continue;
        }

        for (uint32 frame = 0; frame < got; ++frame) {
            for (uint32 channel = 0; channel < channels; ++channel) {
                interleaved[static_cast<usize>(frame) * channels + channel] =
                    targets[channel][frame];
            }
        }

        if (auto written = entry.file->Write(
                Span<const float>(interleaved, static_cast<usize>(got) * channels));
            !written) {
            FailGraphWave(entry, "written", written.Error());
            continue;
        }

        graphWaveFrames_ += got;
    }
}

void AudioDeviceContext::ApplyGraphWaveEvent(
    GraphWaveEntry& entry, const soundgraph::SoundGraphWaveEvent& event) noexcept {
    if (entry.file->IsOpen()) {
        if (auto closed = entry.file->Close(); !closed) {
            FailGraphWave(entry, "closed", closed.Error());
        }
    }

    if (event.kind != soundgraph::SoundGraphWaveEventKind::Open) {
        return;
    }

    // prefix를 다듬는다(경로 구분자·예약 문자·제어 문자는 '_', 비면 Output — UE는 다듬지 않는다).
    char prefix[soundgraph::SoundGraphWavePrefixBytes];
    const uint32 bytes = event.prefixBytes < soundgraph::SoundGraphWavePrefixBytes
                             ? event.prefixBytes
                             : soundgraph::SoundGraphWavePrefixBytes;
    for (uint32 index = 0; index < bytes; ++index) {
        prefix[index] = IsUnsafeFileNameByte(event.prefix[index]) ? '_' : event.prefix[index];
    }

    const StringView name = bytes != 0 ? StringView(prefix, bytes) : DefaultGraphWavePrefix;
    auto number = NextGraphWaveNumber(name);
    if (!number) {
        FailGraphWave(entry, "numbered", number.Error());
        return;
    }

    StringBuilder<GraphWavePathInlineBytes> path(allocator_);
    if (!path.TryAppendFormat("{}/{}_{}{}", graphCaptureDirectory_.View(), name, number.Value(),
                              GraphWaveExtension)) {
        FailGraphWave(entry, "named", ErrorCode::OutOfMemory);
        return;
    }

    if (auto opened = entry.file->Open(path.CString(), entry.channels, entry.sampleRate); !opened) {
        FailGraphWave(entry, "opened", opened.Error());
        return;
    }

    entry.warned = false;
    Log::Info(LogAudioGraphWaveWriters, "Sound graph wave writer started {Path}", path.View());
}

void AudioDeviceContext::FailGraphWave(GraphWaveEntry& entry, StringView what,
                                       ErrorCode error) noexcept {
    ++graphWaveFailures_;
    if (!entry.warned) {
        entry.warned = true;
        Log::Warning(LogAudioGraphWaveWriters,
                     "Sound graph wave writer file could not be {What} ({Error}); it stops "
                     "writing until the next enable",
                     what, ErrorCodeName(error));
    }

    if (entry.file->IsOpen()) {
        (void)entry.file->Close();
    }
}

Result<uint32> AudioDeviceContext::NextGraphWaveNumber(StringView prefix) noexcept {
    for (GraphWaveCounter& counter : graphWaveCounters_) {
        if (SameAsciiNoCase(counter.prefix.View(), prefix)) {
            return Result<uint32>::Success(counter.next++);
        }
    }

    // 처음 쓰는 prefix: 폴더를 만들고 있는 최대 번호 + 1에서 시작한다(UE FNumberedFileCache).
    platform::FileSystem& files = platform::PhysicalFileSystem();
    const StringView directory = graphCaptureDirectory_.View();
    if (const platform::FileStatus made =
            platform::MakeDirectoryTree(files, directory.Data(), directory.ByteCount());
        !made) {
        return Result<uint32>::Failure(ErrorCode::IoError);
    }

    NumberScan scan{prefix, 0};
    if (const platform::FileStatus listed = files.EnumerateDirectory(
            directory.Data(), directory.ByteCount(), &VisitNumberedWave, &scan);
        !listed) {
        return Result<uint32>::Failure(ErrorCode::IoError);
    }

    GraphWaveCounter counter(allocator_);
    if (!counter.prefix.TryAssign(prefix) || !graphWaveCounters_.TryPushBack(Move(counter))) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    graphWaveCounters_[graphWaveCounters_.Size() - 1].next = scan.highest + 2;
    return Result<uint32>::Success(scan.highest + 1);
}

void AudioDeviceContext::FillGraphWaveStats(AudioControlStats& stats) const noexcept {
    uint64 dropped = graphWaveDroppedRetired_;
    uint32 files = 0;
    for (const GraphWaveEntry& entry : graphWaves_) {
        if (!entry.link) {
            continue;
        }

        dropped += entry.ring->Dropped();
        files += entry.file->IsOpen() ? 1u : 0u;
    }

    stats.graphWaveFiles = files;
    stats.graphWaveFrames = graphWaveFrames_;
    stats.graphWaveDropped = dropped;
    stats.graphWaveFailures = graphWaveFailures_;
}

} // namespace rocks
