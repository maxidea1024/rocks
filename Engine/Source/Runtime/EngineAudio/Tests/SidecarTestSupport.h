#pragma once

#include <AssetRuntime/StreamedBulk.h>
#include <Audio/AudioPlatformData.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

#include <string.h>

// sidecar 시험 공용 도구다(Docs/Design/AudioSystem 3.46.8·3.60.4절): 메모리 파일을 읽고 완료를
// 시험이 내보내는 범위 IO(AssetManagerConfig::streamedIo에 넣는다)와, 플랫폼 데이터를 패키지에 둘
// 앞부분과 sidecar에 둘 payload로 나누는 계산이다. 시간 대기 없음.
namespace rocks::engine_audio_test {

// 완료를 시험이 내보내는 범위 IO다(hold면 쌓아 두고 Complete가 내보낸다).
class GateStreamedIo final : public StreamedBulkIo {
public:
    struct File {
        explicit File(Allocator& allocator) noexcept : path(allocator), bytes(allocator) {
        }

        String path;
        Array<uint8> bytes;
    };

    struct Held {
        StreamedBulkIoRead* read = nullptr;
        File* file = nullptr;
        bool cancelled = false;
    };

    explicit GateStreamedIo(Allocator& allocator) noexcept : files(allocator), held(allocator) {
        // File 주소가 열린 파일 handle이라 옮기지 않는다.
        (void)files.TryReserve(MaxFiles);
    }

    bool Add(StringView path, Span<const uint8> bytes) noexcept {
        if (files.Size() == MaxFiles) {
            return false;
        }

        auto added = files.TryEmplaceBack(files.GetAllocator());
        return added && added.Value()->path.TryAssign(path) &&
               added.Value()->bytes.TryAppend(bytes);
    }

    Result<StreamedBulkFile*> Open(const char* path, usize pathBytes, Span<uint8> header,
                                   uint64& fileBytes) noexcept override {
        for (File& file : files) {
            if (file.path.View() != StringView(path, pathBytes)) {
                continue;
            }

            fileBytes = file.bytes.Size();
            for (usize index = 0; index < header.Size(); ++index) {
                header[index] = index < file.bytes.Size() ? file.bytes[index] : 0;
            }

            return Result<StreamedBulkFile*>::Success(reinterpret_cast<StreamedBulkFile*>(&file));
        }

        return Result<StreamedBulkFile*>::Failure(ErrorCode::NotFound);
    }

    Result<void> Read(StreamedBulkFile& opened, StreamedBulkIoRead& read) noexcept override {
        const Held entry{&read, reinterpret_cast<File*>(&opened), false};
        if (hold) {
            (void)held.TryPushBack(entry);
            return Result<void>::Success();
        }

        Finish(entry);
        return Result<void>::Success();
    }

    void Cancel(StreamedBulkIoRead& read) noexcept override {
        for (Held& entry : held) {
            if (entry.read == &read) {
                entry.cancelled = true;
            }
        }
    }

    void Release(StreamedBulkIoRead&) noexcept override {
    }

    void Close(StreamedBulkFile*) noexcept override {
    }

    void Complete() noexcept {
        while (!held.IsEmpty()) {
            const Held entry = held[0];
            (void)held.TryRemoveAt(0);
            Finish(entry);
        }
    }

    Array<File> files;
    Array<Held> held;
    bool hold = false;

private:
    static constexpr usize MaxFiles = 4;

    static void Finish(const Held& entry) noexcept {
        StreamedBulkIoRead& read = *entry.read;
        StreamedBulkIoResult result;
        if (entry.cancelled) {
            result.error = ErrorCode::Cancelled;
        } else {
            const Array<uint8>& bytes = entry.file->bytes;
            const uint64 available =
                read.offset >= bytes.Size()
                    ? 0
                    : (bytes.Size() - read.offset < read.bytes ? bytes.Size() - read.offset
                                                               : read.bytes);
            memcpy(read.destination, bytes.Data() + read.offset, static_cast<usize>(available));
            result.bytes = available;
        }

        read.complete(read, result);
    }
};

// 플랫폼 데이터의 앞부분(메타 + 청크 0)과 payload 영역 byte 수다.
struct PlatformSplit {
    usize prefixBytes = 0;
    usize metaBytes = 0;
};

inline PlatformSplit SplitOf(Span<const uint8> platform) noexcept {
    PlatformSplit split;
    auto view = audio::AudioPlatformDataView::Parse(platform);
    if (view) {
        const audio::AudioChunkEntry chunk0 = view.Value().Chunk(0);
        split.metaBytes = view.Value().MetaBytes();
        split.prefixBytes =
            split.metaBytes + static_cast<usize>(chunk0.payloadOffset) + chunk0.payloadBytes;
    }

    return split;
}

} // namespace rocks::engine_audio_test
