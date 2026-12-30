#include <SmartObjects/SmartObjectBuildContext.h>
#include <SmartObjectsTestFixtures/TestRuntimeBehavior.h>
#include <SmartObjectsTestFixtures/TestSlotBehavior.h>

namespace rocks::smart_object_fixture {

Result<UniquePtr<SmartObjectRuntimeBehavior>>
TestSlotBehavior::CreateRuntimeBehavior(SmartObjectBuildContext& context) const noexcept {
    using Made = Result<UniquePtr<SmartObjectRuntimeBehavior>>;
    if (failCreate) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    if (returnNull) {
        return Made::Success(UniquePtr<SmartObjectRuntimeBehavior>());
    }

    return context.MakeBehavior<TestRuntimeBehavior>(marker);
}

} // namespace rocks::smart_object_fixture
