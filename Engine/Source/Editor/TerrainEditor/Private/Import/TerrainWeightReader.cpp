// 칠 layer마다의 weight 파일을 작업 스레드에서 읽기(Docs/Design/Terrain 8.10.6절 TN8e2).
#include "TerrainWeightReader.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Platform/File.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>

namespace rocks {

TerrainWeightReader::TerrainWeightReader(platform::FileSystem& files) noexcept
    : files_(files), scheduler_(TerrainAllocator()) {
}

TerrainWeightReader::~TerrainWeightReader() {
    Clear();
    if (isStarted_) {
        if (auto stopped = scheduler_.Shutdown(WorkerShutdownMode::Cancel); !stopped) {
            Log::Error(LogTerrainEditor, "The layer file worker did not stop: {Error}",
                       ErrorCodeName(stopped.Error()));
        }
    }
}

Result<void> TerrainWeightReader::StartScheduler() noexcept {
    if (isStarted_) {
        return Result<void>::Success();
    }

    auto started = scheduler_.Start({.workerCount = 1});
    isStarted_ = started.IsOk();
    return started;
}

void TerrainWeightReader::Drop(Entries& entries) noexcept {
    for (Entry& entry : entries) {
        if (entry.task.IsValid()) {
            // 이미 읽는 중이면 끝까지 돌고, 그 결과는 작업 스레드가 놓는다.
            (void)entry.task.RequestCancel();
            entry.task.Reset();
        }
    }

    entries.Clear();
}

bool TerrainWeightReader::IsReading(const Entries& entries) noexcept {
    for (const Entry& entry : entries) {
        if (entry.task.IsValid()) {
            return true;
        }
    }

    return false;
}

bool TerrainWeightReader::Update(Entries& entries) noexcept {
    bool isAnyDone = false;
    for (Entry& entry : entries) {
        if (!entry.task.IsValid()) {
            continue;
        }

        const auto status = entry.task.Status();
        if (status && (status.Value().state == WorkerTaskState::Pending ||
                       status.Value().state == WorkerTaskState::Running ||
                       status.Value().state == WorkerTaskState::Completing)) {
            continue;
        }

        entry.task.Reset();
        isAnyDone = true;
    }

    return isAnyDone;
}

bool TerrainWeightReader::Update() noexcept {
    const bool isOpened = Update(opened_);
    return Update(loaded_) || isOpened;
}

const TerrainWeightReading* TerrainWeightReader::FindIn(const Entries& entries,
                                                        Name layer) noexcept {
    for (const Entry& entry : entries) {
        if (entry.layer == layer) {
            return entry.task.IsValid() ? nullptr : entry.reading.Get();
        }
    }

    return nullptr;
}

Result<void> TerrainWeightReader::Start(const Request& request, bool flipY,
                                        const TerrainFileFormatRegistry& formats,
                                        const TerrainFileSize* size, Entries& entries) noexcept {
    if (auto started = StartScheduler(); !started) {
        return started;
    }

    auto made = SharedPtr<TerrainWeightReading>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const SharedPtr<TerrainWeightReading> reading = Move(made.Value());
    reading->flipY = flipY;
    if (auto copied = reading->path.TryAssign(request.path); !copied) {
        return copied;
    }

    // 넣지 못하면 읽기를 시작하지 않는다.
    if (auto reserved = entries.TryReserve(entries.Size() + 1); !reserved) {
        return reserved;
    }

    const Optional<TerrainFileSize> wanted =
        size != nullptr ? Optional<TerrainFileSize>(*size) : Optional<TerrainFileSize>();
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        TerrainAllocator(),
        [&files = files_, reading, wanted,
         format = formats.FindWeight(request.path)](WorkerTaskContext& context) mutable noexcept {
            if (context.IsCancellationRequested()) {
                return;
            }

            TerrainWeightReading& result = *reading;
            result.Open(files, Move(format));
            if (wanted && !result.report.IsError() && !context.IsCancellationRequested()) {
                result.Read(files, *wanted);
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

    return entries.TryPushBack(
        Entry{.layer = request.layer, .reading = reading, .task = Move(submitted.Value())});
}

void TerrainWeightReader::Sync(Span<const Request> requests, bool flipY,
                               const TerrainFileFormatRegistry& formats) noexcept {
    const auto isFor = [flipY](const Entry& entry, const Request& request) noexcept {
        return entry.layer == request.layer && entry.reading->flipY == flipY &&
               entry.reading->path.View() == request.path;
    };
    Entries kept(TerrainAllocator());
    if (auto reserved = kept.TryReserve(requests.Size()); !reserved) {
        Log::Error(LogTerrainEditor, "The layer files could not be opened: {Error}",
                   ErrorCodeName(reserved.Error()));
        return;
    }

    for (const Request& request : requests) {
        for (Entry& entry : opened_) {
            if (entry.reading && isFor(entry, request)) {
                (void)kept.TryPushBack(Move(entry));
                break;
            }
        }
    }

    Drop(opened_);
    opened_ = Move(kept);
    for (const Request& request : requests) {
        bool isOpened = false;
        for (const Entry& entry : opened_) {
            isOpened = isOpened || entry.layer == request.layer;
        }

        if (isOpened) {
            continue;
        }

        if (auto started = Start(request, flipY, formats, nullptr, opened_); !started) {
            Log::Error(LogTerrainEditor, "Opening the layer file {File} could not start: {Error}",
                       request.path, ErrorCodeName(started.Error()));
        }
    }
}

void TerrainWeightReader::Forget(Name layer) noexcept {
    for (usize index = opened_.Size(); index > 0; --index) {
        Entry& entry = opened_[index - 1];
        if (entry.layer == layer) {
            if (entry.task.IsValid()) {
                (void)entry.task.RequestCancel();
            }

            (void)opened_.TryRemoveAt(index - 1);
        }
    }
}

Result<void> TerrainWeightReader::Load(Span<const Request> requests, bool flipY,
                                       const TerrainFileFormatRegistry& formats,
                                       const TerrainFileSize& size) noexcept {
    Unload();
    for (const Request& request : requests) {
        if (auto started = Start(request, flipY, formats, &size, loaded_); !started) {
            Unload();
            return started;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
