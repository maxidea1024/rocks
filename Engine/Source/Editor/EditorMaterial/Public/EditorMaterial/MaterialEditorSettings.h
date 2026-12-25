#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 머티리얼 미리보기의 도형이다(UE EThumbnailPrimType). Mesh는 고른 정적 메시다.
ROCKS_ENUM()
enum class MaterialPreviewShape : uint8 {
    Sphere = 0,
    Cylinder = 1,
    Plane = 2,
    Cube = 3,
    ShaderBall = 4,
    Mesh = 5
};

// 머티리얼 편집기 사용자 설정이다(Docs/Design/MaterialEditor 6.3절 7 — UE UMaterialEditorOptions).
// 미리보기 툴바에서 마지막으로 고른 도형을 다음에 여는 머티리얼이 쓴다. 머티리얼에
// `preview.mesh`가 있으면 그 메시가 먼저다. 툴바가 고치므로 설정 화면에는 나오지 않는다(Edit
// 아님). EditorMaterial 모듈이 등록한다.
//
// 사용 예:
//   const MaterialEditorSettings* settings = config.Find<MaterialEditorSettings>();
//   const bool sphere = settings->previewShape == MaterialPreviewShape::Sphere;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "MaterialEditor"),
             DisplayName = "Material Editor", Help = "How the material editor previews materials.")
struct MaterialEditorSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(UserConfig) MaterialPreviewShape previewShape = MaterialPreviewShape::Sphere;
    // previewShape가 Mesh일 때의 정적 메시나 스킨 메시다. null이면 Sphere를 보인다.
    ROCKS_PROPERTY(UserConfig) AssetId previewMesh;
    // 그래프를 고치는 대로 미리보기와 진단을 갱신한다(12.4절 — UE bLivePreviewUpdate). 툴바의 Live
    // Update에서 바꾸고 다음에 여는 창의 처음 값이 된다.
    ROCKS_PROPERTY(UserConfig) bool livePreview = true;
    // 편집 중인 머티리얼로 보일 메시 슬롯이다(12.5절 MED35 — UE PreviewMeshMaterialSlots). 비트 n이
    // 슬롯 n이고 처음에는 0번 슬롯 하나다.
    ROCKS_PROPERTY(UserConfig) uint64 previewSlots = 1;
    // 시간에 따라 달라지는 노드의 그림을 움직인다(12.5b절 — UE bRealtimeExpressionViewport).
    ROCKS_PROPERTY(UserConfig) bool realtimeNodes = false;
    // 그래프를 고칠 때마다 모든 노드의 그림을 다시 만든다(12.5b절 MED46 — UE
    // bAlwaysRefreshAllPreviews). 끄면 바뀐 노드만이다.
    ROCKS_PROPERTY(UserConfig) bool allNodePreviews = true;
};

} // namespace rocks::editor
