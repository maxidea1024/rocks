#pragma once

#include <AssetRuntime/PackageWriter.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::clip_retarget {

// source의 bulk를 하나씩 읽고 메모리에 남기지 않는다. 그대로 읽으면 닫은 패키지의 트랙이 다음
// GC까지 남는다. ReadBulk가 준 범위는 다음 ReadBulk까지 유효하다.
//
//   TransientBulkSource bulk(*info.store, allocator);
//   LoadClipSource(clip.source, bulk, names, source);
class TransientBulkSource final : public PackageBulkSource {
public:
    TransientBulkSource(PackageBulkSource& source, Allocator& allocator) noexcept
        : source_(&source), scratch_(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return source_->ReadTransientBulk(ref, scratch_);
    }

    Result<Span<const uint8>> ReadTransientBulk(const BulkDataRef& ref,
                                                Array<uint8>& scratch) noexcept override {
        return source_->ReadTransientBulk(ref, scratch);
    }

private:
    PackageBulkSource* source_;
    Array<uint8> scratch_;
};

} // namespace rocks::clip_retarget
