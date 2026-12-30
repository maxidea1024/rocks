#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialRecordItems.h"

#include <Core/Move.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::editor {

Result<void> CopyRecordItems(Allocator& allocator, nodegraph::NodePropertyReader& source,
                             StringView field, const TypeSchema& element, usize count,
                             Array<Array<uint8>>& out) noexcept {
    auto items = source.OpenStructArray(field, element);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    for (usize index = 0; index < items.Value().Count() && index < count; ++index) {
        auto item = items.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        nodegraph::NodePropertyWriter copy(allocator, element);
        if (auto copied = copy.CopyFieldsExcept(item.Value(), {}); !copied) {
            return copied;
        }

        if (auto added = AddRecordItem(copy, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddRecordItem(nodegraph::NodePropertyWriter& item, Array<Array<uint8>>& out) noexcept {
    auto record = item.Finish();
    return record ? out.TryPushBack(Move(record.Value())) : Result<void>::Failure(record.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
