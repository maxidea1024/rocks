#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <HlodBuild/HlodJobChoice.h>
#include <HlodBuild/HlodStandInResult.h>

namespace rocks::hlod_job {

// 일 파일의 내용이다.
struct JobRecord {
    explicit JobRecord(Allocator& allocator) noexcept : choice(allocator) {
    }

    // 일을 시작할 때 자료의 publishId와 이 일이 확정할 번호다.
    Guid base;
    Guid publishId;
    HlodJobChoice choice;
    // 게시된 결과를 실제로 재사용하지 않는지다. choice.force여도 거짓일 수 있다
    // (HlodJobFolder::IsForced).
    bool isForced = false;
};

// 오류: 할당 실패.
Result<Array<uint8>> WriteJob(Allocator& allocator, const JobRecord& job) noexcept;
Result<Array<uint8>> WriteResult(Allocator& allocator, const HlodStandInResult& result) noexcept;

// 오류: CorruptData(잘렸거나 바뀌었거나 다른 판의 파일이다), 할당 실패.
Result<JobRecord> ReadJob(Allocator& allocator, Span<const uint8> bytes) noexcept;
Result<HlodStandInResult> ReadResult(Allocator& allocator, Span<const uint8> bytes) noexcept;

} // namespace rocks::hlod_job
