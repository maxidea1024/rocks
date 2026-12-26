#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Platform/File.h>

// 저장하지 않은 bulk를 임시 파일로 내보내는 곳이다(Docs/Design/AssetSystem 7.1절 28 — A2m). 여러
// FilePackageBulkStore가 하나를 함께 써서 메모리 상한을 합으로 지킨다.
namespace rocks {

// 저장하지 않은 bulk의 raw를 메모리에 두는 합 상한이다(기본 1 GiB).
inline constexpr uint64 UnsavedBulkResidentBytes = uint64{1} << 30;
// 임시 폴더 하나를 동시에 쓸 수 있는 세션(프로세스 안의 UnsavedBulkSpill) 수다.
inline constexpr uint32 MaxUnsavedBulkSessions = 64;

// 저장하지 않은 bulk의 메모리 합을 세고, 상한을 넘는 raw를 임시 파일에 둔다.
//
// 폴더 배치: `<directory>/<자리>.lock`과 `<directory>/<자리>/<번호>.bulk`. 자리는 0부터
// MaxUnsavedBulkSessions - 1까지다. 세션은 처음 파일을 쓸 때 잠글 수 있는 가장 앞 자리를 잡고 끝날
// 때까지 잠금을 쥔다. 그래서 잠글 수 있는 자리에 있는 파일은 죽은 프로그램이 남긴 것이다. 잠금
// 파일은 지우지 않는다(platform::FileLock의 규칙).
//
// 수명: 이것을 쓰는 모든 저장소보다 오래 살아야 한다. 소멸자가 자기 자리의 폴더를 지운다.
//
// 스레드: 저장소와 같은 스레드에서 쓴다.
//
// 사용 예:
//   UnsavedBulkSpill spill(allocator, files);
//   if (auto set = spill.SetDirectory("C:/Game/Intermediate/UnsavedBulk"); !set) { ... }
//   FilePackageBulkStore store(allocator, cache, &spill);
//   auto ref = store.AddUnsaved(Move(bytes));   // 합이 상한을 넘으면 파일로 간다
class ROCKS_ASSETRUNTIME_API UnsavedBulkSpill {
public:
    // residentLimit은 메모리에 두는 합 상한이다. files는 이 객체보다 오래 살아야 한다.
    UnsavedBulkSpill(Allocator& allocator, platform::FileSystem& files,
                     uint64 residentLimit = UnsavedBulkResidentBytes) noexcept;
    ~UnsavedBulkSpill();
    UnsavedBulkSpill(const UnsavedBulkSpill&) = delete;
    UnsavedBulkSpill& operator=(const UnsavedBulkSpill&) = delete;

    // 임시 폴더의 절대 경로를 정한다(구분자 '/', 끝 '/' 없음). 폴더는 처음 쓸 때 만든다. 오류: 빈
    // 경로·이미 자리를 잡음 InvalidArgument, 할당 실패.
    Result<void> SetDirectory(StringView directory) noexcept;

    // bytes를 메모리에 더 두어도 상한 안인지다.
    bool Fits(uint64 bytes) const noexcept {
        return bytes <= residentLimit_ && resident_ <= residentLimit_ - bytes;
    }

    // 메모리에 둔 raw를 센다(Hold)·뺀다(Unhold). 상한을 넘어도 센다(판정은 Fits가 한다).
    void Hold(uint64 bytes) noexcept {
        resident_ += bytes;
    }

    void Unhold(uint64 bytes) noexcept;

    // bytes를 새 임시 파일에 쓰고 그 번호(1 이상)를 준다. 실패하면 파일을 남기지 않는다. 오류:
    // 폴더를 정하지 않음 InvalidArgument, 모든 자리가 쓰이는 중 Busy, 폴더·잠금·쓰기 IO 오류, 할당
    // 실패.
    Result<uint64> Write(Span<const uint8> bytes) noexcept;

    // 번호의 파일을 out에 읽는다. expectedBytes는 쓴 크기다. 내용의 hash는 부르는 쪽이 확인한다.
    // 오류: 크기가 다르면 CorruptData, 열기·읽기 IO 오류, 할당 실패.
    Result<void> Read(uint64 number, uint64 expectedBytes, Array<uint8>& out) noexcept;

    // 번호의 파일을 지운다. 지우지 못하면 로그 Warning을 남기고 다음 정리에 맡긴다.
    void Remove(uint64 number) noexcept;

    // 메모리에 둔 합과 지금 있는 파일 수다.
    uint64 ResidentBytes() const noexcept {
        return resident_;
    }

    usize FileCount() const noexcept {
        return fileCount_;
    }

    // directory에서 죽은 프로그램이 남긴 자리의 파일을 지운다(쓰이는 중인 자리는 건드리지 않는다).
    // directory가 없으면 아무 일도 하지 않는다. 지운 자리 수를 준다. 자리 하나를 지우지 못하면 로그
    // Warning을 남기고 계속한다. 오류: directory를 볼 수 없음(그 IO 오류), 할당 실패.
    static Result<uint32> RemoveLeftovers(Allocator& allocator, platform::FileSystem& files,
                                          StringView directory) noexcept;

private:
    Result<void> Open() noexcept;
    Result<void> FilePath(uint64 number, String& out) const noexcept;

    Allocator* allocator_;
    platform::FileSystem* files_;
    uint64 residentLimit_;
    uint64 resident_ = 0;
    String directory_;
    // 잡은 자리의 폴더다(비면 아직 잡지 않았다).
    String session_;
    platform::FileLock lock_;
    uint64 nextNumber_ = 1;
    usize fileCount_ = 0;
};

} // namespace rocks
