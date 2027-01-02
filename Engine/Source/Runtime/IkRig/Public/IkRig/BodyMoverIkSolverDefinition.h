#pragma once

#include <IkRig/IkSolverDefinition.h>
#include <IkRig/BodyMoverIkSettings.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig에 적는 몸통 솔버다(Docs/Design/IkRig 3.5절 — UE FIKRigBodyMoverSolver).
ROCKS_CLASS(DisplayName = "Body Mover IK")
class ROCKS_IKRIG_API BodyMoverIkSolverDefinition final : public IkSolverDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit BodyMoverIkSolverDefinition(Allocator& allocator) noexcept
        : IkSolverDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
    void Validate(IkRigValidateContext& context) const noexcept override;
    IkSolverLinks Links() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Solver") BodyMoverIkSettings settings;
};

} // namespace rocks
