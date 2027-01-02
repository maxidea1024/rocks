#pragma once

#include <Core/Text/Name.h>
#include <IkRig/IkSolverDefinition.h>
#include <Meta/Annotations.h>

namespace rocks::ik_rig_fixture {

// TestLiftIkSolverDefinition::CreateSolver가 하는 일이다.
ROCKS_ENUM()
enum class TestIkCreation : uint8 {
    Works,
    // Unsupported 오류를 준다.
    Fails,
    // 빈 포인터를 준다.
    GivesNothing,
};

// 게임이 만드는 것과 같은 방식으로 만든 솔버다. bone을 위로 height만큼 올린다.
ROCKS_CLASS()
class ROCKS_IKRIGTESTFIXTURES_API TestLiftIkSolverDefinition final : public IkSolverDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestLiftIkSolverDefinition(Allocator& allocator) noexcept
        : IkSolverDefinition(allocator) {
    }

    Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
    void Validate(IkRigValidateContext& context) const noexcept override;
    IkSolverLinks Links() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Lift") Name bone;
    ROCKS_PROPERTY(Edit, Category = "Lift", Units = "Centimeters") float height = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Lift") TestIkCreation creation = TestIkCreation::Works;
};

} // namespace rocks::ik_rig_fixture
