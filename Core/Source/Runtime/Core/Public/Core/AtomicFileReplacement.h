#pragma once

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

namespace rocks {

// 파일 하나의 원자 교체를 쓰기와 바꾸기로 나눈 것이다. 함께 읽히는 파일이 여럿일 때 모두 임시
// 파일에 다 쓴 뒤에 바꾼다. 쓰다가 실패하면(디스크가 가득 참 등) 어느 파일도 바뀌지 않는다. 파일이
// 하나면 WriteFileAtomically를 쓴다.
//
// 사용 예:
//   AtomicFileReplacement values(files, allocator);
//   AtomicFileReplacement size(files, allocator);
//   if (values.Write(folder, "Peak.raw", heights) && size.Write(folder, "Peak.json", text)) {
//       auto replaced = values.Commit();
//       ...
//   }
//
// 수명: files와 allocator를 빌린다. Commit하지 않고 부수면 임시 파일을 지운다. 스레드 하나에서
// 쓴다.
class ROCKS_CORE_API AtomicFileReplacement final {
public:
    AtomicFileReplacement(platform::FileSystem& files, Allocator& allocator) noexcept
        : files_(files), target_(allocator), temp_(allocator) {
    }
    ~AtomicFileReplacement();

    AtomicFileReplacement(const AtomicFileReplacement&) = delete;
    AtomicFileReplacement& operator=(const AtomicFileReplacement&) = delete;

    // directory를 만들고(없으면) 그 안의 임시 파일에 bytes를 쓴다. fileName은 그대로다. 한 번만
    // 부른다. 오류: 이미 썼으면 InvalidArgument, 디렉터리나 임시 파일을 만들지 못함, 쓰기, Flush,
    // Close의 IO 오류(FileErrorCode — 임시 파일은 지운다), 임시 이름 발급 실패, 할당 실패.
    Result<void> Write(StringView directory, StringView fileName, Span<const uint8> bytes) noexcept;

    // 위와 같되 대상을 경로 하나로 받는다. 경로를 나눴다가 다시 붙이지 않는다(WriteFileAtomically).
    // path가 비었거나 구분자로 끝나도 InvalidArgument다.
    Result<void> Write(StringView path, Span<const uint8> bytes) noexcept;

    // 임시 파일로 fileName을 바꾼다. 오류: 쓴 것이 없으면 InvalidArgument, 바꾸기의 IO
    // 오류(FileErrorCode — 임시 파일은 지운다, 대상은 그대로).
    Result<AtomicWriteOutcome> Commit() noexcept;

private:
    // 경로 글자 예상 크기다(보통 경로는 할당 없이 만든다).
    static constexpr usize PathTextBytes = 256;

    bool IsUsed() const noexcept {
        return isWritten_ || !target_.View().IsEmpty();
    }

    // target_ 곁의 임시 파일에 쓴다.
    Result<void> WriteTemporary(Span<const uint8> bytes) noexcept;
    // 임시 파일을 만든다. 폴더가 없으면 만들고 다시 한다.
    platform::FileStatus CreateTemporary(platform::File& file) noexcept;
    void Discard() noexcept;

    platform::FileSystem& files_;
    StringBuilder<PathTextBytes> target_;
    StringBuilder<PathTextBytes> temp_;
    bool isWritten_ = false;
};

} // namespace rocks
