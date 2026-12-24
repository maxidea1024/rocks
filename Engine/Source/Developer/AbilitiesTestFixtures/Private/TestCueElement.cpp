#include <AbilitiesTestFixtures/TestCueElement.h>
#include <AbilitiesTestFixtures/TestCueProbe.h>
#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/CueRuntimeElement.h>

namespace rocks::abilities_fixture {

namespace {

class TestCueRuntime final : public CueRuntimeElement {
public:
    explicit TestCueRuntime(int32 mark) noexcept : mark_(mark) {
    }

    Result<void> Play(CuePlayContext& context) const noexcept override {
        TestCueProbe* const probe = TestCueProbe::Current();
        return probe != nullptr && probe->onPlay ? probe->onPlay(mark_, context)
                                                 : Result<void>::Success();
    }

private:
    int32 mark_;
};

} // namespace

TestCueElement::~TestCueElement() noexcept = default;

Result<UniquePtr<CueRuntimeElement>>
TestCueElement::CreateRuntimeElement(CueDataReader& reader) const noexcept {
    using Made = Result<UniquePtr<CueRuntimeElement>>;
    if (strength < 0.0f) {
        if (auto rejected = reader.Reject("the strength must not be negative"); !rejected) {
            return Made::Failure(rejected.Error());
        }
    }

    if (endless && !reader.IsLoop()) {
        if (auto rejected = reader.Reject("an endless cue must be in the loop list"); !rejected) {
            return Made::Failure(rejected.Error());
        }
    }

    return makesNothing ? Made::Success({}) : reader.MakeElement<TestCueRuntime>(mark);
}

} // namespace rocks::abilities_fixture
