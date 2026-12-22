#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorCVars.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks::editor {

namespace {

// 콘솔 이름 영역이다(기본 영역 테이블에 없다 — Docs/Design/MeshEditor 8.3절 5).
constexpr StringView MeshConsoleRegion = "mesh";

// UE PersonaMeshDetails.cpp 83행·StaticMeshEditorTools.cpp 86행과 같은 기본값·설명이다(이름은 CVar
// 이름 규칙 — 설명 끝에 UE 이름).
constinit CVar<bool> SkeletalMeshOverlayVar =
    cvar::Var("mesh.skeletal.ui_show_material_slot_overlay", false)
        .Help("Whether skeletal mesh editor show material overlay per material slot UI (UE "
              "SkeletalMesh.FeatureFlags.UI.ShowMaterialSlotOverlayMaterial).");

constinit CVar<bool> StaticMeshOverlayVar =
    cvar::Var("mesh.static.ui_show_material_slot_overlay", false)
        .Help("Whether Static mesh editor show material overlay per material slot UI (UE "
              "StaticMesh.FeatureFlags.UI.ShowMaterialSlotOverlayMaterial).");

} // namespace

Result<void> RegisterMeshEditorCVars(config::ConfigContext& context) noexcept {
    // 영역이 이미 있으면(두 번째 등록·다른 모듈) 그대로 쓴다 — 변수 등록도 같은 핸들이면 멱등이다.
    if (auto region = context.RegisterConsoleRegion(MeshConsoleRegion);
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(SkeletalMeshOverlayVar, StaticMeshOverlayVar);
}

bool MeshOverlayCVarOn(MeshEditorKind kind) noexcept {
    if (config::detail::CurrentBinding().snapshot == nullptr) {
        return false;
    }

    return kind == MeshEditorKind::Skeletal ? SkeletalMeshOverlayVar.Get()
                                            : StaticMeshOverlayVar.Get();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
