#include <Abilities/EffectDataReader.h>
#include <AbilitiesTestFixtures/TestCalculationProbe.h>
#include <AbilitiesTestFixtures/TestMagnitudeCalculation.h>

namespace rocks::abilities_fixture {

namespace {

class TestRuntimeCalculation final : public MagnitudeRuntimeCalculation {
public:
    TestRuntimeCalculation(TestCalculationProbe* probe, EffectCaptureIndex attribute) noexcept
        : probe_(probe), attribute_(attribute) {
    }

    Result<float> Calculate(const EffectCalculationContext& context) const noexcept override {
        if (probe_ != nullptr) {
            ++probe_->calls;
            if (probe_->calculate) {
                return probe_->calculate(context, attribute_);
            }
        }

        const Optional<float> value = context.Read(attribute_);
        return value.HasValue() ? Result<float>::Success(value.Value())
                                : Result<float>::Failure(ErrorCode::NotFound);
    }

    EffectDependency* DependsOn(const EffectCalculationContext& context) const noexcept override {
        if (probe_ == nullptr) {
            return MagnitudeRuntimeCalculation::DependsOn(context);
        }

        ++probe_->asked;
        return probe_->dependency;
    }

private:
    TestCalculationProbe* probe_ = nullptr;
    EffectCaptureIndex attribute_{};
};

} // namespace

TestMagnitudeCalculation::~TestMagnitudeCalculation() noexcept = default;

Result<UniquePtr<MagnitudeRuntimeCalculation>>
TestMagnitudeCalculation::CreateRuntimeCalculation(EffectDataReader& reader) const noexcept {
    using Made = Result<UniquePtr<MagnitudeRuntimeCalculation>>;
    if (makesNothing) {
        return Made::Success({});
    }

    EffectCaptureIndex captured;
    if (!attribute.IsNull()) {
        if (auto read = reader.Capture(attribute, side, snapshot, captured); !read) {
            return Made::Failure(read.Error());
        }
    }

    return reader.MakeCalculation<TestRuntimeCalculation>(probe, captured);
}

} // namespace rocks::abilities_fixture
