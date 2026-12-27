#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceDetails.h"
#include "MaterialInstanceRow.h"
#include "MaterialInstanceRowLabel.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

struct MaterialInstanceDetails::RowBatch {
    struct Part {
        explicit Part(Allocator& allocator) noexcept : tag(allocator) {
        }

        String tag;
        ObjectHandle object{};
        Text childNames[MaterialInstanceChannelCount];
    };

    explicit RowBatch(Allocator& allocator) noexcept : parts(allocator), rows(allocator) {
    }

    // 줄이 parts를 빌리므로 먼저 자리를 잡는다.
    Result<void> Reserve(usize count) noexcept {
        if (auto reserved = parts.TryReserve(count); !reserved) {
            return reserved;
        }

        return rows.TryReserve(count);
    }

    // object의 field를 보이는 줄을 더한다.
    Result<InspectorCustomRow*> Add(StringView tag, StringView field,
                                    ObjectHandle object) noexcept {
        using RowResult = Result<InspectorCustomRow*>;
        if (parts.Size() == parts.Capacity()) {
            return RowResult::Failure(ErrorCode::CapacityExceeded);
        }

        Part part(parts.GetAllocator());
        part.object = object;
        if (auto named = part.tag.TryAssign(tag); !named) {
            return RowResult::Failure(named.Error());
        }

        if (auto added = parts.TryPushBack(Move(part)); !added) {
            return RowResult::Failure(added.Error());
        }

        InspectorCustomRow row;
        row.tag = parts.Last().tag.View();
        row.field = field;
        row.objects = Span<const ObjectHandle>(&parts.Last().object, 1);
        if (auto added = rows.TryPushBack(Move(row)); !added) {
            return RowResult::Failure(added.Error());
        }

        return RowResult::Success(&rows.Last());
    }

    Array<Part> parts;
    Array<InspectorCustomRow> rows;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
