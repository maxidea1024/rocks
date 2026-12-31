#include "BakeBulkSource.h"

#include "BakeBulkReader.h"

namespace rocks::bake_bulk {

Result<Span<const uint8>> BakeBulkSource::ReadBulk(const BulkDataRef& ref) noexcept {
    for (const BakeBulk& bulk : bulks_) {
        if (bulk.ref != ref) {
            continue;
        }

        if (auto read = reader_.Read(bulk, bytes_); !read) {
            return Result<Span<const uint8>>::Failure(read.Error());
        }

        return Result<Span<const uint8>>::Success(bytes_.View());
    }

    return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::bake_bulk
