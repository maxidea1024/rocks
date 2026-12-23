// 높이 파일을 작업 스레드에서 쓰기(Docs/Design/Terrain 8.9.8절).
#include "TerrainHeightWriter.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleFile.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

// 쓰는 파일 하나다. 다 쓰면 image는 비고 report에 결과가 있다.
struct TerrainHeightWriter::Writing {
    String path{TerrainAllocator()};
    TerrainHeightImage image;
    TerrainFileReport report;
};

TerrainHeightWriter::TerrainHeightWriter(platform::FileSystem& files) noexcept
    : files_(files), scheduler_(TerrainAllocator()) {
}

TerrainHeightWriter::~TerrainHeightWriter() {
    (void)Finish();
    if (isStarted_) {
        if (auto stopped = scheduler_.Shutdown(WorkerShutdownMode::Drain); !stopped) {
            Log::Error(LogTerrainEditor, "The height file worker did not stop: {Error}",
                       ErrorCodeName(stopped.Error()));
        }
    }
}

Result<void> TerrainHeightWriter::StartScheduler() noexcept {
    if (isStarted_) {
        return Result<void>::Success();
    }

    auto started = scheduler_.Start({.workerCount = 1});
    isStarted_ = started.IsOk();
    return started;
}

Result<void> TerrainHeightWriter::Start(StringView path, TerrainHeightFormatRef format,
                                        TerrainHeightImage&& image) noexcept {
    if (IsWriting()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // path가 지울 결과의 것일 수 있어 먼저 복사한다.
    auto made = SharedPtr<Writing>::TryMake(TerrainAllocator());
    Result<void> ready =
        made ? made.Value()->path.TryAssign(path) : Result<void>::Failure(made.Error());
    writing_ = {};
    if (ready) {
        ready = StartScheduler();
    }

    if (!ready) {
        return ready;
    }

    SharedPtr<Writing> writing = Move(made.Value());
    writing->image = Move(image);
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        TerrainAllocator(),
        [&files = files_, writing, format = Move(format)](WorkerTaskContext&) mutable noexcept {
            Writing& now = *writing;
            now.report = TerrainHeightFile::Write(files, now.path.View(), format, now.image);
            // 결과는 오래 남는다. 큰 값과 형식의 모듈까지 붙들지 않는다.
            now.image = {};
            format = {};
        });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto submitted = scheduler_.Submit(Move(body.Value()));
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    task_ = Move(submitted.Value());
    writing_ = Move(writing);
    return Result<void>::Success();
}

bool TerrainHeightWriter::Update() noexcept {
    if (!task_.IsValid()) {
        return false;
    }

    const auto status = task_.Status();
    if (status) {
        switch (status.Value().state) {
        case WorkerTaskState::Pending:
        case WorkerTaskState::Running:
        case WorkerTaskState::Completing:
            return false;
        case WorkerTaskState::Succeeded:
        case WorkerTaskState::Failed:
        case WorkerTaskState::Cancelled:
            break;
        }
    }

    task_.Reset();
    return true;
}

bool TerrainHeightWriter::Finish() noexcept {
    if (!task_.IsValid()) {
        return false;
    }

    // 만든 스레드에서 끝없이 기다리므로 실패하지 않는다.
    if (auto waited = task_.Wait(); !waited) {
        Log::Error(LogTerrainEditor, "Waiting for the height file {File} failed: {Error}", Path(),
                   ErrorCodeName(waited.Error()));
    }

    task_.Reset();
    return true;
}

const TerrainFileReport& TerrainHeightWriter::Report() const noexcept {
    ROCKS_ASSERT(!IsWriting());
    return writing_ ? writing_->report : none_;
}

StringView TerrainHeightWriter::Path() const noexcept {
    return writing_ ? writing_->path.View() : StringView();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
