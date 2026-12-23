#include "CurveHandleDrag.h"

#include "CurveShapeRestore.h"
#include "CurveTangentHandles.h"

namespace rocks::ui {

CurveHandleDrag::CurveHandleDrag(Allocator& allocator) noexcept
    : allocator_(allocator), groups_(allocator) {
}

bool CurveHandleDrag::IsEmpty() const noexcept {
    return groups_.IsEmpty();
}

usize CurveHandleDrag::CurveCount() const noexcept {
    return groups_.Size();
}

CurveId CurveHandleDrag::CurveAt(usize index) const noexcept {
    return groups_[index].curve;
}

Result<void> CurveHandleDrag::AddCurve(CurveId curve, CurveSource& source, const CurveSpace& space,
                                       Span<const CurveKeyView> keys,
                                       const CurveSelection& selection) noexcept {
    Group group(allocator_);
    group.curve = curve;
    group.source = &source;
    for (usize i = 0; i < keys.Size(); ++i) {
        const CurveKeyView& key = keys[i];
        const auto dragged = [&](CurveKeyPart part) noexcept {
            return selection.Contains({curve, key.handle, part}) && HasCurveHandle(keys, i, part);
        };
        Handle handle{.arrive = dragged(CurveKeyPart::Arrive),
                      .leave = dragged(CurveKeyPart::Leave)};
        if (!handle.arrive && !handle.leave) {
            continue;
        }

        handle.lastArrive = CurveHandleOffset(space, key.shape, CurveKeyPart::Arrive);
        handle.lastLeave = CurveHandleOffset(space, key.shape, CurveKeyPart::Leave);
        auto added = group.start.TryPushBack(key);
        if (added) {
            added = group.handles.TryPushBack(handle);
        }

        if (added) {
            added = group.last.TryPushBack({.handle = key.handle});
        }

        if (!added) {
            return added;
        }
    }

    return group.start.IsEmpty() ? Result<void>::Success()
                                 : groups_.TryPushBack(rocks::Move(group));
}

Result<void> CurveHandleDrag::Move(usize index, const CurveSpace& space, Vec2 pixels,
                                   bool keepLength, bool keepDirection) noexcept {
    Group& group = groups_[index];
    for (usize i = 0; i < group.start.Size(); ++i) {
        const CurveKeyShape& start = group.start[i].shape;
        Handle& handle = group.handles[i];
        if (handle.arrive) {
            SolveCurveHandle(space, start, CurveKeyPart::Arrive, pixels, keepLength, keepDirection,
                             handle.lastArrive, group.last[i]);
        }

        if (handle.leave) {
            SolveCurveHandle(space, start, CurveKeyPart::Leave, pixels, keepLength, keepDirection,
                             handle.lastLeave, group.last[i]);
        }
    }

    auto edited = group.source->EditKeys(group.last.View(), CurveChange::Interactive);
    group.moved = group.moved || edited;
    return edited;
}

Result<void> CurveHandleDrag::Finish() noexcept {
    for (const Group& group : groups_) {
        if (!group.moved) {
            continue;
        }

        if (auto edited = group.source->EditKeys(group.last.View(), CurveChange::Final); !edited) {
            return edited;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveHandleDrag::Cancel() noexcept {
    Result<void> result = Result<void>::Success();
    for (const Group& group : groups_) {
        if (!group.moved) {
            continue;
        }

        auto restored = RestoreCurveShapes(allocator_, *group.source, group.start.View());
        if (!restored && result) {
            result = rocks::Move(restored);
        }
    }

    return result;
}

void CurveHandleDrag::Clear() noexcept {
    groups_.Clear();
}

} // namespace rocks::ui
