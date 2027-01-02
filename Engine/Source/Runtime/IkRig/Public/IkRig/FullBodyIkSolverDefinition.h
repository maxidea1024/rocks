#pragma once

#include <IkRig/IkSolverDefinition.h>
#include <IkRig/FullBodyIkSettings.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig에 적는 전신 솔버다(Docs/Design/IkRig 4.1절 — UE FIKRigFullBodyIKSolver).
ROCKS_CLASS(DisplayName = "Full Body IK")
class ROCKS_IKRIG_API FullBodyIkSolverDefinition final : public IkSolverDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit FullBodyIkSolverDefinition(Allocator& allocator) noexcept
        : IkSolverDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<IkSolver>> CreateSolver(Allocator& allocator) const noexcept override;
    void Validate(IkRigValidateContext& context) const noexcept override;
    IkSolverLinks Links() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Solver") FullBodyIkSettings settings;
};

} // namespace rocks
