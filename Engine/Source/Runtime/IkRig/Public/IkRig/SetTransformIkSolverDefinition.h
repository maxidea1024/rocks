#pragma once

#include <IkRig/IkSolverDefinition.h>
#include <IkRig/SetTransformIkSettings.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig에 적는 본 정하기 솔버다(Docs/Design/IkRig 3.6절 — UE FIKRigSetTransform).
ROCKS_CLASS(DisplayName = "Set Transform IK")
class ROCKS_IKRIG_API SetTransformIkSolverDefinition final : public IkSolverDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit SetTransformIkSolverDefinition(Allocator& allocator) noexcept
        : IkSolverDefinition(allocator) {
    }

    Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
    void Validate(IkRigValidateContext& context) const noexcept override;
    IkSolverLinks Links() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Solver") SetTransformIkSettings settings;
};

} // namespace rocks
