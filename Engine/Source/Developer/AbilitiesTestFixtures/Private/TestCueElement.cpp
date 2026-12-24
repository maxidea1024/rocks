#include <AbilitiesTestFixtures/TestCueElement.h>
#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/CueRuntimeElement.h>

namespace rocks::abilities_fixture {

namespace {

class TestCueRuntime final : public CueRuntimeElement {
public:
    Result<void> Play(CuePlayContext& context) const noexcept override {
        (void)context;
        return Result<void>::Success();
    }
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

    return makesNothing ? Made::Success({}) : reader.MakeElement<TestCueRuntime>();
}

} // namespace rocks::abilities_fixture
