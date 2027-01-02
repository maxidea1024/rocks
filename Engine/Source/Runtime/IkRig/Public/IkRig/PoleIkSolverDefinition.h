#pragma once

#include <IkRig/IkSolverDefinition.h>
#include <IkRig/PoleIkSettings.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig에 적는 꺾는 방향 솔버다(Docs/Design/IkRig 3.4절 — UE FIKRigPoleSolver).
ROCKS_CLASS(DisplayName = "Pole IK")
class ROCKS_IKRIG_API PoleIkSolverDefinition final : public IkSolverDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit PoleIkSolverDefinition(Allocator& allocator) noexcept : IkSolverDefinition(allocator) {
    }

    Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
    void Validate(IkRigValidateContext& context) const noexcept override;
    IkSolverLinks Links() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Solver") PoleIkSettings settings;
};

} // namespace rocks
