#include "CurveShapeRestore.h"

#include <Core/Containers/Array.h>

namespace rocks::ui {

Result<void> RestoreCurveShapes(Allocator& allocator, CurveSource& source,
                                Span<const CurveKeyView> keys) noexcept {
    // 꺾기 말고는 한쪽 접선을 쓰면 다른 쪽도 바뀐다. 꺾기로 값을 모두 쓴 뒤 방식만 돌린다.
    Array<CurveKeyEdit> values(allocator);
    Array<CurveKeyEdit> modes(allocator);
    auto reserved = values.TryReserve(keys.Size());
    if (reserved) {
        reserved = modes.TryReserve(keys.Size());
    }

    if (!reserved) {
        return reserved;
    }

    for (const CurveKeyView& key : keys) {
        (void)values.TryPushBack({.handle = key.handle,
                                  .interp = key.shape.interp,
                                  .tangentMode = CurveTangentMode::Break,
                                  .tangentWeight = key.shape.tangentWeight,
                                  .arriveTangent = key.shape.arriveTangent,
                                  .leaveTangent = key.shape.leaveTangent,
                                  .arriveWeight = key.shape.arriveWeight,
                                  .leaveWeight = key.shape.leaveWeight});
        if (key.shape.tangentMode != CurveTangentMode::Break) {
            (void)modes.TryPushBack({.handle = key.handle, .tangentMode = key.shape.tangentMode});
        }
    }

    auto restored = source.EditKeys(values.View(), CurveChange::Final);
    return restored && !modes.IsEmpty() ? source.EditKeys(modes.View(), CurveChange::Final)
                                        : Move(restored);
}

} // namespace rocks::ui
