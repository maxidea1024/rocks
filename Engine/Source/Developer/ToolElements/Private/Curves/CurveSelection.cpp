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
