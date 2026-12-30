#pragma once

#include <AssetRuntime/StreamedBulk.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Platform/Thread.h>
#include <string.h>

// 완료를 시험이 내보내는 범위 IO다(Docs/Design/AssetSystem 20.6절 — StreamedBulkIo). hold면 읽기를
// 쌓아 두고 Complete가 내보내며, 아니면 Read 안에서 바로 끝낸다. 취소는 쌓인 읽기를 Cancelled로
// 표시한다(Complete가 내보낸다 — completeOnCancel이면 별도 스레드가 바로 내보낸다). 파일은 메모리
// byte다.
//
// 사용 예:
//   GateStreamedIo io(allocator);
//   io.Add(scene.SidecarPathAt(index), scene.SidecarAt(index).View());
//   rig.config.streamedIo = &io;
namespace rocks::asset_test {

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
        ++reads;
        const Held entry{&read, reinterpret_cast<File*>(&opened), false};
        if (hold) {
            (void)held.TryPushBack(entry);
            return Result<void>::Success();
        }

        Finish(entry);
        return Result<void>::Success();
    }

    void Cancel(StreamedBulkIoRead& read) noexcept override {
        for (usize index = 0; index < held.Size(); ++index) {
            if (held[index].read != &read) {
                continue;
            }

            held[index].cancelled = true;
            // completeOnCancel이면 취소한 읽기를 별도 스레드에서 Cancelled로 내보낸다. 실제 IO처럼
            // Cancel 밖에서 끝내야 한다 — StreamedBulk는 Cancel 동안 요청을 핀으로 붙들고, 검증
            // 작업은 핀이 풀릴 때까지 기다린다(Cancel 안에서 끝내면 자기 교착). 자리가 없으면
            // 표시만 남는다(Complete가 내보낸다).
            if (completeOnCancel && cancelJobCount_ < MaxCancelJobs) {
                CancelJob& job = cancelJobs_[cancelJobCount_];
                job.entry = held[index];
                if (job.thread.Start(
                        [](void* context) noexcept {
                            Finish(static_cast<CancelJob*>(context)->entry);
                        },
                        &job) != platform::ThreadStatus::Success) {
                    return;
                }

                ++cancelJobCount_;
                (void)held.TryRemoveAt(index);
            }

            return;
        }
    }

    // completeOnCancel로 띄운 완료 스레드를 모두 합류한다(소멸자도 부른다).
    void JoinCancelled() noexcept {
        for (usize index = 0; index < cancelJobCount_; ++index) {
            (void)cancelJobs_[index].thread.Join();
        }

        cancelJobCount_ = 0;
    }

    ~GateStreamedIo() noexcept {
        JoinCancelled();
    }

    void Release(StreamedBulkIoRead&) noexcept override {
    }

    void Close(StreamedBulkFile*) noexcept override {
    }

    // 쌓인 읽기 가운데 맨 앞 하나만 내보낸다(두 읽기를 함께 기다리는지 볼 때 — 없으면 아무것도
    // 하지 않는다).
    void CompleteFirst() noexcept {
        if (held.IsEmpty()) {
            return;
        }

        const Held entry = held[0];
        (void)held.TryRemoveAt(0);
        Finish(entry);
    }

    // 쌓인 읽기 가운데 맨 뒤 하나만 내보낸다(없으면 아무것도 하지 않는다).
    void CompleteLast() noexcept {
        if (held.IsEmpty()) {
            return;
        }

        const Held entry = held[held.Size() - 1];
        (void)held.TryPopBack();
        Finish(entry);
    }

    // 쌓인 읽기 가운데 맨 앞 하나를 error로 끝낸다(한 읽기만 실패할 때 — 없으면 아무것도 하지
    // 않는다).
    void FailFirst(ErrorCode error) noexcept {
        if (held.IsEmpty()) {
            return;
        }

        StreamedBulkIoRead& read = *held[0].read;
        (void)held.TryRemoveAt(0);
        StreamedBulkIoResult result;
        result.error = error;
        read.complete(read, result);
    }

    // 쌓인 읽기를 순서대로 내보낸다.
    void Complete() noexcept {
        while (!held.IsEmpty()) {
            const Held entry = held[0];
            (void)held.TryRemoveAt(0);
            Finish(entry);
        }
    }

    Array<File> files;
    Array<Held> held;
    // 시작한 읽기 수다.
    uint32 reads = 0;
    bool hold = false;
    // 참이면 Cancel이 그 읽기를 별도 스레드에서 Cancelled로 끝낸다(아니면 Complete가 내보낸다).
    bool completeOnCancel = false;

private:
    static constexpr usize MaxFiles = 8;
    static constexpr usize MaxCancelJobs = 8;

    // Cancel 밖에서 읽기 하나를 끝내는 스레드다.
    struct CancelJob {
        Held entry;
        platform::Thread thread;
    };

    CancelJob cancelJobs_[MaxCancelJobs];
    usize cancelJobCount_ = 0;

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

} // namespace rocks::asset_test
