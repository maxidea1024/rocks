#include "StreamingPartitionBuilder.h"

#include <WorldStreamingEditor/StreamingPartition.h>

namespace rocks {

Result<void> BuildStreamingPartition(const StreamingPartitionInput& input,
                                     StreamingPartition& out) noexcept {
    out.persistentRows.Clear();
    out.cells.Clear();
    out.issues.Clear();

    detail::StreamingPartitionBuilder builder(input, out);
    auto built = builder.Build();
    if (!built) {
        out.persistentRows.Clear();
        out.cells.Clear();
    }

    return built;
}

} // namespace rocks
