#pragma once

#include "BakeBulk.h"

#include <AssetRuntime/PackageWriter.h>
#include <Core/Containers/Span.h>

namespace rocks::bake_bulk {

class BakeBulkReader;

// 자리를 받아 둔 bulk들을 PackageBulkSource로 읽는다. 원본 메시의 빌드처럼 그 모양으로 받는 곳에
// 쓴다. 목록에 없는 것은 NotFound다. 돌려준 byte는 다음 호출까지 쓸 수 있다. 스레드 하나가 쓴다.
class BakeBulkSource final : public PackageBulkSource {
public:
    // reader와 bulks는 이 객체보다 오래 살아야 한다.
    BakeBulkSource(BakeBulkReader& reader, Span<const BakeBulk> bulks,
                   Allocator& allocator) noexcept
        : reader_(reader), bulks_(bulks), bytes_(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override;

private:
    BakeBulkReader& reader_;
    Span<const BakeBulk> bulks_;
    Array<uint8> bytes_;
};

} // namespace rocks::bake_bulk
