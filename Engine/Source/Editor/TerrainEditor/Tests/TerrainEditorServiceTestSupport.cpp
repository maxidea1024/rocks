#include "TerrainEditorServiceTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainEditor/TerrainEditor.module.generated.h>

namespace rocks::test::terrain_editor::service_support {

bool ServiceRegisterTerrainTypes(ModuleRegistration& modules) noexcept {
    // 물리 재질은 충돌 소스 시험이 만든다(layer info의 physicalMaterial 참조 대상).
    // 머티리얼은 구멍 검사 시험이 만든다. 지형 편집 모드는 도구 설정 객체를 만든다.
    // spline 메시의 Actor는 메시 컴포넌트를 가진다. 메시는 socket 시험이 만든다.
    return RegisterWorldIntegrationTypes(modules).IsOk() && RegisterTerrainTypes(modules).IsOk() &&
           RegisterMeshTypes(modules).IsOk() && RegisterPhysicsAssetsTypes(modules).IsOk() &&
           RegisterMaterialTypes(modules).IsOk() &&
           generated::TerrainEditor::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::test::terrain_editor::service_support

#endif // ROCKS_WITH_EDITOR_DATA
