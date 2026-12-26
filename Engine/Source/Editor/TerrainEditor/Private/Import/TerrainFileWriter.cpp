// 높이와 weight 파일을 작업 스레드에서 쓰기(Docs/Design/Terrain 8.9.8절, 8.10.6절, 9.8.6절).
#include "TerrainFileWriter.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainExportFiles.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <TerrainTools/Files/TerrainSampleFile.h>

namespace rocks {

// 쓰는 묶음 하나의 결과다. 파일은 더한 차례로 하나씩 쓰므로 잠그지 않는다.
struct TerrainFileWriter::Writing {
    template <class TSample>
    void Write(platform::FileSystem& system, const TerrainSampleExport<TSample>& file) noexcept {
        TerrainFileReport written =
            TerrainSampleFile<TSample>::Write(system, file.path.View(), file.format, file.image);
        if (written.IsError()) {
            // 결과에는 처음 실패한 파일만 남는다.
            Log::Error(LogTerrainEditor, "The terrain could not be written to {File}: {Error}",
                       file.path.View(), ErrorCodeName(written.error));
        }

        const bool isWorse = written.IsError() ? !report.IsError()
                                               : report.outcome == TerrainFileOutcome::Success &&
                                                     written.outcome != report.outcome;
        if (isWorse) {
            report = Move(written);
            // 담지 못하면 첫 파일의 이름으로 알린다. 로그에는 맞는 이름이 있다.
            (void)reported.TryAssign(file.path.View());
        }
    }

    // 첫 파일의 경로다. 쓰는 동안 만든 스레드가 읽는다.
    String first{TerrainAllocator()};
    usize count = 0;
    TerrainFileReport report;
    // report의 파일의 경로다.
    String reported{TerrainAllocator()};
    // End가 준 주의와 그 파일이다. 만든 스레드만 쓴다.
    TerrainFileReport note;
    String noted{TerrainAllocator()};
};

TerrainFileWriter::TerrainFileWriter(platform::FileSystem& files, usize maxHeldBytes) noexcept
    : files_(files), maxHeldBytes_(maxHeldBytes), scheduler_(TerrainAllocator()) {
}

TerrainFileWriter::~TerrainFileWriter() {
    isOpen_ = false;
    (void)Finish();
    if (isStarted_) {
        if (auto stopped = scheduler_.Shutdown(WorkerShutdownMode::Drain); !stopped) {
            Log::Error(LogTerrainEditor, "The terrain file writer did not stop: {Error}",
                       ErrorCodeName(stopped.Error()));
        }
    }
}

Result<void> TerrainFileWriter::StartScheduler() noexcept {
    if (isStarted_) {
        return Result<void>::Success();
    }

    auto started = scheduler_.Start({.workerCount = 1});
    isStarted_ = started.IsOk();
    return started;
}

// --- 시작

Result<void> TerrainFileWriter::Start(StringView path, TerrainHeightFormatRef format,
                                      TerrainHeightImage&& image) noexcept {
    TerrainExportFiles files;
    TerrainSampleExport<uint16> height;
    if (auto copied = height.path.TryAssign(path); !copied) {
        return copied;
    }

    height.format = Move(format);
    height.image = Move(image);
    if (auto added = files.heights.TryPushBack(Move(height)); !added) {
        return added;
    }

    return Start(Move(files));
}

Result<void> TerrainFileWriter::Start(TerrainExportFiles&& files) noexcept {
    const StringView first = !files.heights.IsEmpty()   ? files.heights[0].path.View()
                             : !files.weights.IsEmpty() ? files.weights[0].path.View()
                                                        : StringView();
    if (auto begun = Begin(files.Count(), first); !begun) {
        return begun;
    }

    Result<void> added = Result<void>::Success();
    for (usize index = 0; added && index < files.heights.Size(); ++index) {
        added = Add(Move(files.heights[index]));
    }

    for (usize index = 0; added && index < files.weights.Size(); ++index) {
        added = Add(Move(files.weights[index]));
    }

    if (added) {
        End();
    } else {
        Abandon();
    }

    return added;
}

Result<void> TerrainFileWriter::Begin(usize count, StringView firstPath) noexcept {
    if (IsWriting()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // firstPath는 앞 결과의 것일 수 있다.
    const SharedPtr<Writing> previous = Move(writing_);
    writing_ = {};
    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto started = StartScheduler(); !started) {
        return started;
    }

    auto made = SharedPtr<Writing>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto named = made.Value()->first.TryAssign(firstPath); !named) {
        return named;
    }

    made.Value()->count = count;
    writing_ = Move(made.Value());
    isActive_ = true;
    isOpen_ = true;
    return Result<void>::Success();
}

Result<void> TerrainFileWriter::Add(TerrainSampleExport<uint16>&& file) noexcept {
    return AddFile(Move(file));
}

Result<void> TerrainFileWriter::Add(TerrainSampleExport<uint8>&& file) noexcept {
    return AddFile(Move(file));
}

template <class TSample>
Result<void> TerrainFileWriter::AddFile(TerrainSampleExport<TSample>&& file) noexcept {
    ROCKS_ASSERT(isOpen_);
    const usize bytes = file.image.values.Size() * sizeof(TSample);
    DropWritten();
    while (!pending_.IsEmpty() &&
           (pending_.Size() >= MaxPending || heldBytes_ + bytes > maxHeldBytes_)) {
        WaitForFirst();
    }

    // 맡긴 뒤에 실패하지 않게 자리부터 만든다.
    if (auto reserved = pending_.TryReserve(MaxPending); !reserved) {
        return reserved;
    }

    using File = TerrainSampleExport<TSample>;
    auto kept = SharedPtr<File>::TryMake(TerrainAllocator(), Move(file));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    // 그림과 형식은 작업이 끝날 때 함께 놓인다. 큰 값과 형식의 모듈까지 붙들지 않는다.
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        TerrainAllocator(), [&system = files_, writing = writing_, item = Move(kept.Value())](
                                WorkerTaskContext&) noexcept { writing->Write(system, *item); });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    WorkerSubmitOptions options;
    if (!pending_.IsEmpty()) {
        options.orderDependencies = Span<const WorkerTaskHandle>(&pending_.Last().task, 1);
    }

    auto submitted = scheduler_.Submit(Move(body.Value()), {}, options);
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    Pending added;
    added.task = Move(submitted.Value());
    added.bytes = bytes;
    (void)pending_.TryPushBack(Move(added)); // 자리를 확보했다
    heldBytes_ += bytes;
    return Result<void>::Success();
}

void TerrainFileWriter::End(TerrainFileReport&& note, StringView path) noexcept {
    ROCKS_ASSERT(isOpen_);
    isOpen_ = false;
    writing_->note = Move(note);
    // 담지 못하면 첫 파일의 이름으로 알린다. 글에는 맞는 이름이 있다.
    (void)writing_->noted.TryAssign(path);
}

void TerrainFileWriter::Abandon() noexcept {
    isOpen_ = false;
    (void)Finish();
    writing_ = {};
}

// --- 끝

void TerrainFileWriter::Close() noexcept {
    isActive_ = false;
    Writing& done = *writing_;
    if (done.report.outcome == TerrainFileOutcome::Success &&
        done.note.outcome != TerrainFileOutcome::Success) {
        done.report = Move(done.note);
        done.reported = Move(done.noted);
    }
}

void TerrainFileWriter::DropFirst() noexcept {
    heldBytes_ -= pending_[0].bytes;
    (void)pending_.TryRemoveAt(0);
}

void TerrainFileWriter::DropWritten() noexcept {
    while (!pending_.IsEmpty()) {
        if (const auto status = pending_[0].task.Status()) {
            switch (status.Value().state) {
            case WorkerTaskState::Pending:
            case WorkerTaskState::Running:
            case WorkerTaskState::Completing:
                return;
            case WorkerTaskState::Succeeded:
            case WorkerTaskState::Failed:
            case WorkerTaskState::Cancelled:
                break;
            }
        }

        DropFirst();
    }
}

void TerrainFileWriter::WaitForFirst() noexcept {
    // 만든 스레드에서 끝없이 기다리므로 실패하지 않는다.
    if (auto waited = pending_[0].task.Wait(); !waited) {
        Log::Error(LogTerrainEditor, "Waiting for the terrain file {File} failed: {Error}", Path(),
                   ErrorCodeName(waited.Error()));
    }

    DropFirst();
}

bool TerrainFileWriter::Update() noexcept {
    if (!isActive_) {
        return false;
    }

    DropWritten();
    if (isOpen_ || !pending_.IsEmpty()) {
        return false;
    }

    Close();
    return true;
}

bool TerrainFileWriter::Finish() noexcept {
    ROCKS_ASSERT(!isOpen_);
    if (!isActive_) {
        return false;
    }

    while (!pending_.IsEmpty()) {
        WaitForFirst();
    }

    Close();
    return true;
}

const TerrainFileReport& TerrainFileWriter::Report() const noexcept {
    ROCKS_ASSERT(!IsWriting());
    return writing_ ? writing_->report : none_;
}

StringView TerrainFileWriter::Path() const noexcept {
    if (!writing_) {
        return {};
    }

    return IsWriting() || writing_->reported.IsEmpty() ? writing_->first.View()
                                                       : writing_->reported.View();
}

usize TerrainFileWriter::Count() const noexcept {
    return writing_ ? writing_->count : 0;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
