#include <Meta/GeneratedType.h>
#include <Platform/Fatal.h>
#include <WorldConditionsTestFixtures/TestMood.generated.h>
#include <WorldConditionsTestFixtures/TestMood.h>
#include <SmartObjectsTestFixtures/TestMoodSchema.h>

namespace rocks::smart_object_fixture {

Span<const WorldConditionDataDesc> TestMoodSchema::ContextDataDescs() const noexcept {
    constexpr usize BaseCount = 4;
    static WorldConditionDataDesc descs[BaseCount + 1];
    const Span<const WorldConditionDataDesc> base = SmartObjectConditionSchema::ContextDataDescs();
    if (base.Size() != BaseCount) {
        platform::Fatal("The smart object schema has a different number of context values");
    }

    for (usize index = 0; index < BaseCount; ++index) {
        descs[index] = base[index];
    }

    descs[BaseCount] = {MoodName, TypeIdOf<world_condition_fixture::TestMood>(),
                        WorldConditionContextType::Dynamic};
    return descs;
}

} // namespace rocks::smart_object_fixture
