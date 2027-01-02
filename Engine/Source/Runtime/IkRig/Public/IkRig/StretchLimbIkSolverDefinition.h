#pragma once

#include <IkRig/IkSolverDefinition.h>
#include <IkRig/StretchLimbIkSettings.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig에 적는 늘이기 솔버다(Docs/Design/IkRig 3.3절 — UE FIKRigStretchLimbSolver).
ROCKS_CLASS(DisplayName = "Stretch Limb IK")
class ROCKS_IKRIG_API StretchLimbIkSolverDefinition final : public IkSolverDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit StretchLimbIkSolverDefinition(Allocator& allocator) noexcept
        : IkSolverDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
    void Validate(IkRigValidateContext& context) const noexcept override;
    IkSolverLinks Links() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Solver") StretchLimbIkSettings settings;
};

} // namespace rocks
