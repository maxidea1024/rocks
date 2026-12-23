#pragma once

#include "AssetThumbnailStore.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

// 썸네일 폴더의 크기 상한이다(Docs/Design/RocksStrata 52.4절 9).
inline constexpr uint64 AssetThumbnailFolderMaxBytes = uint64{512} * 1024 * 1024;

// 썸네일을 프로젝트 Intermediate/Thumbnails의 PNG로 두는 저장소다(52장 STD340). 읽기·쓰기·정리는
// 자기 워커 하나가 차례로 한다.
//
// 사용 예(셸):
//   AssetThumbnailDiskStore store(allocator, platform::PhysicalFileSystem());
//   if (auto started = store.Start(directory); !started) { /* 그림을 파일에 남기지 않고 쓴다 */ }
//
// 수명: allocator·files는 이 객체보다 오래 살고 여러 스레드에서 써도 되는 것이어야 한다. 소멸자가
// 맡긴 일이 끝나기를 기다린다. UI 스레드 전용이다.
class AssetThumbnailDiskStore final : public AssetThumbnailStore {
public:
    AssetThumbnailDiskStore(Allocator& allocator, platform::FileSystem& files) noexcept;
    ~AssetThumbnailDiskStore() noexcept override;

    AssetThumbnailDiskStore(const AssetThumbnailDiskStore&) = delete;
    AssetThumbnailDiskStore& operator=(const AssetThumbnailDiskStore&) = delete;

    // directory를 쓰기 시작한다. 그전에는 읽을 그림이 없고 쓰기는 버린다. 폴더 정리는 첫 그림을
    // 읽고 맡긴 일이 없을 때 Tick이 한 번 한다(처음 여는 폴더의 그림이 정리를 기다리지 않는다).
    // 오류: 두 번 AlreadyExists, 폴더 이름 복사·워커 시작 실패.
    Result<void> Start(StringView directory) noexcept;

    Result<void> BeginRead(const ContentHash& key) noexcept override;
    AssetThumbnailRead PollRead(const ContentHash& key, raster::RasterImage& out) noexcept override;
    Result<void> Write(const ContentHash& key, raster::RasterImage&& image) noexcept override;
    void Tick() noexcept override;
    bool HasPendingWork() const noexcept override;

private:
    enum class Kind : uint8 {
        Read,
        Write,
        Trim
    };

    // 워커에 맡긴 일 하나다. 끝날 때까지(task) 워커만 image·found·error를 쓴다.
    struct Job {
        explicit Job(Allocator& allocator) noexcept : image(allocator) {
        }

        Kind kind = Kind::Read;
        ContentHash key;
        raster::RasterImage image;
        bool found = false;
        ErrorCode error = ErrorCode::None;
        WorkerTaskHandle task;
    };

    static bool IsFinished(const Job& job) noexcept;
    void Run(Job& job) noexcept;
    Result<void> Submit(UniquePtr<Job>&& job) noexcept;
    Job* FindRead(const ContentHash& key, usize& at) const noexcept;
    // 폴더 정리를 맡긴다.
    Result<void> SubmitTrim() noexcept;

    Allocator& allocator_;
    platform::FileSystem& files_;
    String directory_;
    Array<UniquePtr<Job>> jobs_;
    WorkerScheduler scheduler_;
    // 쓰기·정리의 마지막 오류다(같은 오류가 이어지면 처음 한 번만 남긴다).
    ErrorCode reportedError_ = ErrorCode::None;
    bool started_ = false;
    // 그림을 하나라도 읽어 보았다.
    bool hasRead_ = false;
    bool hasTrimmed_ = false;
};

} // namespace rocks::editor
