#include <ToolElements/Curves/CurveSelection.h>

namespace rocks::ui {

CurveSelection::CurveSelection(Allocator& allocator) noexcept : refs_(allocator) {
}

bool CurveSelection::IsEmpty() const noexcept {
    return refs_.Count() == 0;
}

usize CurveSelection::Size() const noexcept {
    return refs_.Count();
}

bool CurveSelection::ContainsKey(CurveId curve, CurveKeyHandle key) const noexcept {
    return Contains({curve, key, CurveKeyPart::Key}) ||
           Contains({curve, key, CurveKeyPart::Arrive}) ||
           Contains({curve, key, CurveKeyPart::Leave});
}

usize CurveSelection::KeyCount() const noexcept {
    usize count = 0;
    refs_.ForEach([this, &count](const CurveKeyRef& ref) noexcept {
        // 같은 키의 자리 가운데 앞의 것 하나만 센다.
        const bool counted =
            (ref.part != CurveKeyPart::Key && Contains({ref.curve, ref.key, CurveKeyPart::Key})) ||
            (ref.part == CurveKeyPart::Leave &&
             Contains({ref.curve, ref.key, CurveKeyPart::Arrive}));
        count += counted ? 0 : 1;
    });
    return count;
}

bool CurveSelection::Contains(const CurveKeyRef& ref) const noexcept {
    return refs_.Contains(ref);
}

Result<void> CurveSelection::Add(const CurveKeyRef& ref) noexcept {
    auto added = refs_.Add(ref);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void CurveSelection::Remove(const CurveKeyRef& ref) noexcept {
    (void)refs_.Erase(ref);
}

Result<void> CurveSelection::Toggle(const CurveKeyRef& ref) noexcept {
    return refs_.Erase(ref) ? Result<void>::Success() : Add(ref);
}

void CurveSelection::RemoveCurve(CurveId curve) noexcept {
    (void)refs_.EraseIf([curve](const CurveKeyRef& ref) noexcept { return ref.curve == curve; });
}

void CurveSelection::Clear() noexcept {
    refs_.Clear();
}

} // namespace rocks::ui
