#include <Abilities/EffectDataReader.h>
#include <Abilities/EffectRuleState.h>
#include <Abilities/EffectRuntimeRule.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <AbilitiesTestFixtures/TestRuleProbe.h>
#include <Core/Move.h>

namespace rocks::abilities_fixture {

namespace {

class TestRuleState final : public EffectRuleState {
public:
    explicit TestRuleState(TestRuleProbe& probe) noexcept : probe_(probe) {
        ++probe_.liveStates;
    }

    ~TestRuleState() override {
        --probe_.liveStates;
    }

    uint32 calls = 0;

private:
    TestRuleProbe& probe_;
};

class TestRuntimeRule final : public EffectRuntimeRule {
public:
    explicit TestRuntimeRule(TestRuleProbe* probe) noexcept : probe_(probe) {
    }

    Result<UniquePtr<EffectRuleState>> CreateState(Allocator& allocator) const noexcept override {
        using Made = Result<UniquePtr<EffectRuleState>>;
        if (probe_ == nullptr) {
            return Made::Success({});
        }

        probe_->Add({.call = TestRuleCall::CreateState});
        if (probe_->stateError != ErrorCode::None) {
            return Made::Failure(probe_->stateError);
        }

        if (!probe_->makesState) {
            return Made::Success({});
        }

        auto state = UniquePtr<TestRuleState>::TryMake(allocator, *probe_);
        return state ? Made::Success(UniquePtr<EffectRuleState>(Move(state.Value())))
                     : Made::Failure(state.Error());
    }

    bool CanApply(EffectRuleContext& context) const noexcept override {
        Tell(context, {.call = TestRuleCall::CanApply});
        return probe_ == nullptr || probe_->allows;
    }

    void OnApplied(EffectRuleContext& context) const noexcept override {
        Tell(context, {.call = TestRuleCall::Applied});
    }

    void OnExecuted(EffectRuleContext& context) const noexcept override {
        Tell(context, {.call = TestRuleCall::Executed});
    }

    bool OnAttached(EffectRuleContext& context) const noexcept override {
        Tell(context, {.call = TestRuleCall::Attached});
        return probe_ == nullptr || probe_->attaches;
    }

    void OnInhibitionChanged(EffectRuleContext& context, bool inhibited) const noexcept override {
        Tell(context, {.call = TestRuleCall::InhibitionChanged, .inhibited = inhibited});
    }

    void OnRemoved(EffectRuleContext& context,
                   AbilityEffectRemoval reason) const noexcept override {
        Tell(context, {.call = TestRuleCall::Removed, .removal = reason});
    }

private:
    void Tell(EffectRuleContext& context, TestRuleProbe::Seen entry) const noexcept {
        if (probe_ == nullptr) {
            return;
        }

        if (auto* const state = context.State<TestRuleState>()) {
            entry.order = ++state->calls;
        }

        entry.effect = context.Effect();
        entry.stacks = context.StackCount();
        probe_->Add(entry);
        if (probe_->hook) {
            probe_->hook(entry.call, context);
        }
    }

    TestRuleProbe* probe_ = nullptr;
};

} // namespace

TestEffectRule::~TestEffectRule() noexcept = default;

Result<UniquePtr<EffectRuntimeRule>>
TestEffectRule::CreateRuntimeRule(EffectDataReader& reader) const noexcept {
    using Made = Result<UniquePtr<EffectRuntimeRule>>;
    tags::TagIdSet readTags(reader.Dictionary(), reader.GetAllocator());
    if (auto read = reader.ReadTags(tags, readTags); !read) {
        return Made::Failure(read.Error());
    }

    tags::ResolvedTagRequirements readRequirements(reader.Dictionary(), reader.GetAllocator());
    if (auto read = reader.ReadRequirements(requirements, readRequirements); !read) {
        return Made::Failure(read.Error());
    }

    LeveledValueTemplate readAmount;
    if (auto read = reader.ReadLeveled(amount, readAmount); !read) {
        return Made::Failure(read.Error());
    }

    if (amount.value < 0.0f) {
        if (auto rejected = reader.Reject("the amount must not be negative"); !rejected) {
            return Made::Failure(rejected.Error());
        }
    }

    AttributeKey readAttribute{};
    if (!attribute.IsNull()) {
        if (auto read = reader.ReadAttribute(attribute, readAttribute); !read) {
            return Made::Failure(read.Error());
        }
    }

    if (probe != nullptr) {
        probe->readTags = static_cast<uint32>(readTags.Count());
        probe->readRequirements = !readRequirements.IsEmpty();
        probe->readAmount = readAmount.At(1.0f);
        probe->readAttribute = readAttribute;
        probe->readInstant = reader.IsInstant();
    }

    return makesNothing ? Made::Success({})
                        : reader.MakeRule<TestRuntimeRule>(
                              probe != nullptr ? probe : TestRuleProbe::ForCooked());
}

} // namespace rocks::abilities_fixture
