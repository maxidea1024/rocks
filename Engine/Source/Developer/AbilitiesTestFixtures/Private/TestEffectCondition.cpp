#include <Abilities/EffectDataReader.h>
#include <AbilitiesTestFixtures/TestEffectCondition.h>
#include <AbilitiesTestFixtures/TestRuleProbe.h>

namespace rocks::abilities_fixture {

namespace {

class TestRuntimeCondition final : public EffectRuntimeCondition {
public:
    explicit TestRuntimeCondition(TestRuleProbe* probe) noexcept : probe_(probe) {
    }

    bool IsMet(EffectRuleContext& context) const noexcept override {
        if (probe_ == nullptr) {
            return true;
        }

        probe_->Add({.call = TestRuleCall::CanApply,
                     .effect = context.Effect(),
                     .stacks = context.StackCount()});
        if (probe_->hook) {
            probe_->hook(TestRuleCall::CanApply, context);
        }

        return probe_->allows;
    }

private:
    TestRuleProbe* probe_ = nullptr;
};

} // namespace

TestEffectCondition::~TestEffectCondition() noexcept = default;

Result<UniquePtr<EffectRuntimeCondition>>
TestEffectCondition::CreateRuntimeCondition(EffectDataReader& reader) const noexcept {
    return makesNothing ? Result<UniquePtr<EffectRuntimeCondition>>::Success({})
                        : reader.MakeCondition<TestRuntimeCondition>(probe);
}

} // namespace rocks::abilities_fixture
