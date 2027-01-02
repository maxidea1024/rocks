#include <Core/Diagnostics/Log.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveSource{"ToolElements.Curves"};

} // namespace

Result<void> CurveSource::AddKeys(Span<const CurveKeyView> keys,
                                  Array<CurveKeyHandle>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (const CurveKeyView& key : keys) {
        auto added = AddKey(key.time, key.value, key.shape);
        if (added) {
            (void)out.TryPushBack(added.Value());
            continue;
        }

        if (auto removed = RemoveKeys(out.View()); !removed) {
            Log::Error(LogCurveSource, "The added curve keys could not be removed: {Error}",
                       ErrorCodeName(removed.Error()));
        }

        out.Clear();
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
