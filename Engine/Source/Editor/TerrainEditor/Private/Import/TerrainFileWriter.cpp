// 높이와 weight 파일을 작업 스레드에서 쓰기(Docs/Design/Terrain 8.9.8절, 8.10.6절).
#include "TerrainFileWriter.h"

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
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleFile.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

// 쓰는 묶음 하나다. 다 쓰면 값은 비고 report에 결과가 있다.
struct TerrainFileWriter::Writing {
    // 쓰는 동안은 경로만 읽는다.
    TerrainExportFiles files;
    // 첫 파일의 경로다. 쓰는 동안 만든 스레드가 읽는다.
    StringView first;
    TerrainFileReport report;
    // report의 파일의 경로다.
    StringView reported;

    template <class TSample>
    void Write(platform::FileSystem& system, Array<TerrainSampleExport<TSample>>& items) noexcept {
        for (TerrainSampleExport<TSample>& item : items) {
            TerrainFileReport written = TerrainSampleFile<TSample>::Write(system, item.path.View(),
                                                                          item.format, item.image);
            // 결과는 오래 남는다. 큰 값과 형식의 모듈까지 붙들지 않는다.
            item.image = {};
            item.format = {};
            if (written.IsError()) {
                // 결과에는 처음 실패한 파일만 남는다.
                Log::Error(LogTerrainEditor, "The terrain could not be written to {File}: {Error}",
                           item.path.View(), ErrorCodeName(written.error));
            }

            const bool isWorse = written.IsError()
                                     ? !report.IsError()
                                     : report.outcome == TerrainFileOutcome::Success &&
                                           written.outcome != report.outcome;
            if (isWorse) {
                report = Move(written);
                reported = item.path.View();
            }
        }
    }
};

TerrainFileWriter::TerrainFileWriter(platform::FileSystem& files) noexcept
    : files_(files), scheduler_(TerrainAllocator()) {
}

TerrainFileWriter::~TerrainFileWriter() {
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
    if (IsWriting()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    writing_ = {};
    if (files.Count() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto started = StartScheduler(); !started) {
        return started;
    }

    auto made = SharedPtr<Writing>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    SharedPtr<Writing> writing = Move(made.Value());
    writing->files = Move(files);
    const TerrainExportFiles& kept = writing->files;
    writing->first =
        kept.heights.IsEmpty() ? kept.weights[0].path.View() : kept.heights[0].path.View();
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        TerrainAllocator(), [&system = files_, writing](WorkerTaskContext&) noexcept {
            Writing& now = *writing;
            now.Write(system, now.files.heights);
            now.Write(system, now.files.weights);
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

bool TerrainFileWriter::Update() noexcept {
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

bool TerrainFileWriter::Finish() noexcept {
    if (!task_.IsValid()) {
        return false;
    }

    // 만든 스레드에서 끝없이 기다리므로 실패하지 않는다.
    if (auto waited = task_.Wait(); !waited) {
        Log::Error(LogTerrainEditor, "Waiting for the terrain file {File} failed: {Error}", Path(),
                   ErrorCodeName(waited.Error()));
    }

    task_.Reset();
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

    return IsWriting() || writing_->reported.IsEmpty() ? writing_->first : writing_->reported;
}

usize TerrainFileWriter::Count() const noexcept {
    return writing_ ? writing_->files.Count() : 0;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
