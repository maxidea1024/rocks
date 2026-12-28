#pragma once

#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/MagnitudeCalculation.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

struct TestCalculationProbe;

// 게임이 짠 크기 계산이다. 수치 하나를 잡고 probe가 정한 대로 셈한다. probe가 없으면 잡은 수치를
// 그대로 돌려준다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestMagnitudeCalculation final : public MagnitudeCalculation {
    ROCKS_GENERATED_BODY()

public:
    explicit TestMagnitudeCalculation(Allocator& allocator) noexcept
        : MagnitudeCalculation(allocator) {
    }

    ~TestMagnitudeCalculation() noexcept;

    Result<UniquePtr<MagnitudeRuntimeCalculation>>
    CreateRuntimeCalculation(EffectDataReader& reader) const noexcept override;

    // 비면 잡지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Calculation") AttributeRef attribute;
    ROCKS_PROPERTY(Edit, Category = "Calculation")
    AttributeCaptureSide side = AttributeCaptureSide::Source;
    ROCKS_PROPERTY(Edit, Category = "Calculation") bool snapshot = false;

    ROCKS_NATIVE() TestCalculationProbe* probe = nullptr;
    // 참이면 실행 객체 대신 빈 포인터를 돌려준다.
    ROCKS_NATIVE() bool makesNothing = false;
};

} // namespace rocks::abilities_fixture
