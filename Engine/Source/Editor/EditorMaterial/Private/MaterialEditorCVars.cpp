#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCVars.h"

#include <Base/NumericLimits.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks::editor {

namespace {

constexpr StringView MaterialEditorConsoleRegion = "material_editor";

constinit CVar<int32> MaxDerivedInstancesVar =
    cvar::Var("material_editor.max_derived_instances", -1)
        .Help("The most derived material instances that the Platform Stats tab compiles; -1 means "
              "no limit (UE r.MaterialEditor.MaxDerivedMaterialInstances).")
        .Range(-1, NumericLimits<int32>::Max());

} // namespace

Result<void> RegisterMaterialEditorCVars(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion(MaterialEditorConsoleRegion);
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(MaxDerivedInstancesVar);
}

usize MaxMaterialDerivedInstances() noexcept {
    const int32 limit =
        config::detail::CurrentBinding().snapshot != nullptr ? MaxDerivedInstancesVar.Get() : -1;
    return limit < 0 ? NumericLimits<usize>::Max() : static_cast<usize>(limit);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
