#pragma once

#include <AssetRuntime/PackageBulkFile.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class FilePackageBulkStore;
struct BulkDataRef;

namespace platform {

class FileSystem;

} // namespace platform

// 저장소에서 떼어 낸 bulk 하나다(Docs/Design/AssetSystem 7.1절 15). 파일에 있는 bulk는 자리만 쥐고,
// 저장하지 않아 메모리에만 있는 bulk는 사본을 쥔다. 저장소·패키지와 이어져 있지 않으므로 패키지를
// 닫아도 되고 다른 스레드에서 읽어도 된다. 원본이 큰 에셋을 워커가 읽을 때 쓴다.
//
// 사용 예:
//   DetachedBulk source(allocator);
//   if (auto taken = source.Take(*info.store, clip.source.bulk); !taken) { return taken; }
//   ... 워커 ...
//   Array<uint8> scratch(allocator);
//   auto bytes = source.Read(platform::PhysicalFileSystem(), scratch);
class ROCKS_ASSETRUNTIME_API DetachedBulk {
public:
    explicit DetachedBulk(Allocator& allocator) noexcept;

    // store에서 ref를 떼어 낸다. 앞에 쥔 것은 놓는다. 저장소의 스레드에서 부른다. 오류: 빈 ref
    // InvalidArgument, 없는 id NotFound, 크기·해시가 다른 ref TypeMismatch, 저장소의 읽기 오류,
    // 할당 실패. 실패하면 아무것도 쥐지 않는다.
    Result<void> Take(FilePackageBulkStore& store, const BulkDataRef& ref) noexcept;

    // 쥔 bulk의 내용이다. 어느 스레드에서나 부른다. 돌려준 것은 scratch나 이 객체를 가리킨다. 오류:
    // 쥔 것이 없음 NotFound, ReadPackageBulkFile의 오류(그 사이 파일이 바뀌었으면 StaleHandle).
    Result<Span<const uint8>> Read(platform::FileSystem& files,
                                   Array<uint8>& scratch) const noexcept;

private:
    // 파일에 있으면 그 자리다.
    PackageBulkFile where_;
    // 메모리에만 있으면 그 사본이다.
    Array<uint8> bytes_;
    bool isInFile_ = false;
};

} // namespace rocks
