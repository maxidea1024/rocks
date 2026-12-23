// 높이 파일을 작업 스레드에서 읽기(Docs/Design/Terrain 7.9.5절).
#include "TerrainHeightReader.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

// sizes에서 wanted의 자리다. 없으면 첫째다.
usize SizeIndex(Span<const TerrainFileSize> sizes, const TerrainFileSize& wanted) noexcept {
    for (usize index = 0; index < sizes.Size(); ++index) {
        if (sizes[index] == wanted) {
            return index;
        }
    }

    return 0;
}

} // namespace

TerrainHeightReader::TerrainHeightReader(platform::FileSystem& files) noexcept
    : files_(files), scheduler_(TerrainAllocator()) {
}

TerrainHeightReader::~TerrainHeightReader() {
    Clear();
    if (isStarted_) {
        if (auto stopped = scheduler_.Shutdown(WorkerShutdownMode::Cancel); !stopped) {
            Log::Error(LogTerrainEditor, "The height file worker did not stop: {Error}",
                       ErrorCodeName(stopped.Error()));
        }
    }
}

Result<void> TerrainHeightReader::StartScheduler() noexcept {
    if (isStarted_) {
        return Result<void>::Success();
    }

    auto started = scheduler_.Start({.workerCount = 1});
    isStarted_ = started.IsOk();
    return started;
}

Result<void> TerrainHeightReader::Start(StringView path, bool flipY, TerrainHeightFormatRef format,
                                        const TerrainFileSize& size) noexcept {
    // path가 지울 결과의 것일 수 있어 먼저 복사한다.
    auto made = SharedPtr<TerrainHeightReading>::TryMake(TerrainAllocator());
    Result<void> copied =
        made ? made.Value()->path.TryAssign(path) : Result<void>::Failure(made.Error());
    Clear();
    if (!copied) {
        return copied;
    }

    if (auto started = StartScheduler(); !started) {
        return started;
    }

    SharedPtr<TerrainHeightReading> reading = Move(made.Value());

    reading->flipY = flipY;
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        TerrainAllocator(), [&files = files_, reading, size,
                             format = Move(format)](WorkerTaskContext& context) mutable noexcept {
            if (context.IsCancellationRequested()) {
                return;
            }

            TerrainHeightReading& result = *reading;
            result.report = result.file.Open(files, result.path.View(), Move(format), result.flipY);
            if (!result.report.IsError() && !context.IsCancellationRequested()) {
                const usize index = SizeIndex(result.file.Sizes(), size);
                result.image.size = result.file.Sizes()[index];
                result.report.Merge(result.file.Read(files, index, result.image.heights));
            }

            // 결과는 오래 남는다. 형식의 모듈까지 붙들지 않는다.
            result.file.ReleaseFormat();
        });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto submitted = scheduler_.Submit(Move(body.Value()));
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    task_ = Move(submitted.Value());
    reading_ = Move(reading);
    return Result<void>::Success();
}

void TerrainHeightReader::Clear() noexcept {
    if (task_.IsValid()) {
        // 이미 읽는 중이면 끝까지 돌고, 그 결과는 작업 스레드가 놓는다.
        (void)task_.RequestCancel();
        task_.Reset();
    }

    reading_ = {};
}

bool TerrainHeightReader::Update() noexcept {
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

bool TerrainHeightReader::IsFor(StringView path, bool flipY) const noexcept {
    return reading_ && reading_->flipY == flipY && reading_->path.View() == path;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
