#include <Abilities/EffectDataReader.h>
#include <AbilitiesTestFixtures/TestEffectExecution.h>
#include <AbilitiesTestFixtures/TestExecutionProbe.h>

namespace rocks::abilities_fixture {

namespace {

class TestRuntimeExecution final : public EffectRuntimeExecution {
public:
    explicit TestRuntimeExecution(TestExecutionProbe* probe) noexcept : probe_(probe) {
    }

    Result<void> Execute(const EffectExecutionContext& context,
                         EffectExecutionOutput& output) const noexcept override {
        if (probe_ == nullptr) {
            return Result<void>::Success();
        }

        ++probe_->calls;
        return probe_->execute ? probe_->execute(context, output) : Result<void>::Success();
    }

private:
    TestExecutionProbe* probe_ = nullptr;
};

} // namespace

TestEffectExecution::~TestEffectExecution() noexcept = default;

Result<UniquePtr<EffectRuntimeExecution>>
TestEffectExecution::CreateRuntimeExecution(EffectDataReader& reader) const noexcept {
    using Made = Result<UniquePtr<EffectRuntimeExecution>>;
    if (makesNothing) {
        return Made::Success({});
    }

    EffectCaptureIndex ofSource;
    EffectCaptureIndex ofTarget;
    if (!source.IsNull()) {
        if (auto read = reader.Capture(source, AttributeCaptureSide::Source, true, ofSource);
            !read) {
            return Made::Failure(read.Error());
        }
    }

    if (!target.IsNull()) {
        if (auto read = reader.Capture(target, AttributeCaptureSide::Target, false, ofTarget);
            !read) {
            return Made::Failure(read.Error());
        }
    }

    if (probe != nullptr) {
        probe->source = ofSource;
        probe->target = ofTarget;
    }

    return reader.MakeExecution<TestRuntimeExecution>(probe);
}

} // namespace rocks::abilities_fixture
