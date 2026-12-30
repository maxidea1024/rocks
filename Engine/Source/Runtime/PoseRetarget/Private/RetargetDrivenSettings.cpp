#include <Core/Assert.h>
#include <Core/Optional.h>
#include <PoseRetarget/RetargetDrivenSettings.h>

namespace rocks {

Result<void> RetargetDrivenSettings::Connect(Span<const RetargetDrivenField> fields) noexcept {
    ROCKS_ASSERT(slots_.IsEmpty());
    for (const RetargetDrivenField& driven : fields) {
        const RetargetDrivenPlace place = Find(driven.chain, driven.field.View());
        if (place.kind == RetargetDrivenPlace::Kind::None) {
            ROCKS_ASSERT(driven.chain != Name{});
            continue;
        }

        if (auto added = slots_.TryPushBack(Slot{place, driven.source}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void RetargetDrivenSettings::Update(Span<const RetargetCurve> curves,
                                    Span<const RetargetGameValue> gameValues,
                                    Name& missingGameValue) noexcept {
    // 앞 프레임에 맞춘 값이 남으면 안 된다. 예: 최소를 이은 설정은 최소가 오른 프레임에 최대도 함께
    // 오른다.
    Restore();
    for (const Slot& slot : slots_) {
        const Optional<double> value = slot.source.Read(curves, gameValues, missingGameValue);
        if (value.HasValue()) {
            // 칸에 들어가지 않는 값이면 처음 값이 남는다.
            (void)slot.place.Write(value.Value());
        }
    }

    // 하나하나는 쓸 수 있는 값이다. 어느 것이 잘못인지 가릴 수 없다.
    if (!Prepare()) {
        Restore();
    }
}

} // namespace rocks
