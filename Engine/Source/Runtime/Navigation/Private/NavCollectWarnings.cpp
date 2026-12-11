// navigation 수집 Warning 대상 집합(Docs/Design/Navigation 4.10절 NV4a3b).
#include <Navigation/NavCollectWarnings.h>

#include <Navigation/NavigationAllocator.h>

namespace rocks {

NavCollectWarnings::NavCollectWarnings() noexcept : warned_(NavigationAllocator()) {
}

bool NavCollectWarnings::MarkWarned(ObjectHandle target) noexcept {
    Result<InsertOutcome> added = warned_.Add(target);
    return !added || added.Value() == InsertOutcome::Inserted;
}

bool NavCollectWarnings::HasWarned(ObjectHandle target) const noexcept {
    return warned_.Contains(target);
}

void NavCollectWarnings::Clear() noexcept {
    warned_.Clear();
}

} // namespace rocks
