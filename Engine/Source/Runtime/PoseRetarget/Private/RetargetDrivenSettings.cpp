#include <Core/Assert.h>
#include <Core/Optional.h>
#include <PoseRetarget/RetargetDrivenSettings.h>

namespace rocks {

Result<void> RetargetDrivenSettings::Connect(Span<const RetargetDrivenField> fields) noexcept {
    ROCKS_ASSERT(slots_.IsEmpty());
    for (const RetargetDrivenField& driven : fields) {
        const RetargetDrivenPlace place = Find(driven.chain, driven.field.View());
        if (place.kind == RetargetDrivenPlace::Kind::None) {
            continue;
        }

        if (auto added = slots_.TryPushBack(Slot{place, driven.source, place.Read()}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void RetargetDrivenSettings::Update(Span<const RetargetCurve> curves,
                                    Span<const RetargetGameValue> gameValues,
                                    Name& missingGameValue) noexcept {
    for (const Slot& slot : slots_) {
        const Optional<double> value = slot.source.Read(curves, gameValues, missingGameValue);
        if (!value.HasValue() || !slot.place.Write(value.Value())) {
            (void)slot.place.Write(slot.base);
        }
    }

    if (Prepare()) {
        return;
    }

    // 하나하나는 쓸 수 있는 값이다. 어느 것이 잘못인지 가릴 수 없다.
    for (const Slot& slot : slots_) {
        (void)slot.place.Write(slot.base);
    }

    const bool isPrepared = Prepare();
    ROCKS_ASSERT(isPrepared);
    (void)isPrepared;
}

} // namespace rocks
