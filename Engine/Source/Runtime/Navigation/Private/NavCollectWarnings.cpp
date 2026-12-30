// navigation 수집 Warning 대상 집합(Docs/Design/Navigation 4.10절 NV4a3b).
#include <Navigation/NavCollectWarnings.h>

#include <Navigation/NavigationAllocator.h>

namespace rocks {

NavCollectWarnings::NavCollectWarnings() noexcept
    : warnedGeometry_(NavigationAllocator()), warnedModifier_(NavigationAllocator()),
      warnedOwnerElement_(NavigationAllocator()), warnedSource_(NavigationAllocator()) {
}

bool NavCollectWarnings::MarkWarned(ObjectHandle target, NavCollectWarningKind kind) noexcept {
    Result<InsertOutcome> added = SetOf(kind).Add(target);
    return !added || added.Value() == InsertOutcome::Inserted;
}

bool NavCollectWarnings::HasWarned(ObjectHandle target, NavCollectWarningKind kind) const noexcept {
    return SetOf(kind).Contains(target);
}

void NavCollectWarnings::Clear() noexcept {
    warnedGeometry_.Clear();
    warnedModifier_.Clear();
    warnedOwnerElement_.Clear();
    warnedSource_.Clear();
}

HashSet<ObjectHandle>& NavCollectWarnings::SetOf(NavCollectWarningKind kind) noexcept {
    switch (kind) {
    case NavCollectWarningKind::Geometry:
        return warnedGeometry_;
    case NavCollectWarningKind::Modifier:
        return warnedModifier_;
    case NavCollectWarningKind::OwnerElement:
        return warnedOwnerElement_;
    case NavCollectWarningKind::Source:
        return warnedSource_;
    }

    return warnedModifier_;
}

const HashSet<ObjectHandle>& NavCollectWarnings::SetOf(NavCollectWarningKind kind) const noexcept {
    switch (kind) {
    case NavCollectWarningKind::Geometry:
        return warnedGeometry_;
    case NavCollectWarningKind::Modifier:
        return warnedModifier_;
    case NavCollectWarningKind::OwnerElement:
        return warnedOwnerElement_;
    case NavCollectWarningKind::Source:
        return warnedSource_;
    }

    return warnedModifier_;
}

} // namespace rocks
