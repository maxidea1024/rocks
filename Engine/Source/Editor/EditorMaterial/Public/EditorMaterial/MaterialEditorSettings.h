#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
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

// UI 머티리얼의 평면 미리보기 뒤에 까는 것이다(UE EBackgroundType).
ROCKS_ENUM()
enum class MaterialPreviewBackground : uint8 {
    SolidColor ROCKS_ENUMERATOR(DisplayName = "Solid Color") = 0,
    Checkerboard ROCKS_ENUMERATOR(DisplayName = "Checkerboard") = 1
};

// 평면 미리보기의 처음 크기(UI 단위)와 그 범위다(UE DefaultPreviewWidth·Height).
inline constexpr int32 MaterialFlatDefaultSize = 250;
inline constexpr int32 MaterialFlatMinSize = 1;
inline constexpr int32 MaterialFlatMaxSize = 4096;
// 바둑판 무늬 한 벌(칸 둘)의 폭(UI 단위)과 그 범위다(UE FCheckerboardSettings::Size).
inline constexpr int32 MaterialCheckerDefaultSize = 32;
inline constexpr int32 MaterialCheckerMinSize = 2;
inline constexpr int32 MaterialCheckerMaxSize = 4096;

// 머티리얼 편집기 사용자 설정이다(Docs/Design/MaterialEditor 6.3절 7 — UE UMaterialEditorOptions·
// UMaterialEditorSettings). 미리보기 툴바에서 마지막으로 고른 도형을 다음에 여는 머티리얼이 쓴다.
// 머티리얼에 `preview.mesh`가 있으면 그 메시가 먼저다. 툴바에서 바꾸는 값은 설정 화면에 나오지
// 않고(Edit 아님), UI 머티리얼의 평면 미리보기 값만 Editor Preferences의 Material Editor 절에
// 선다(12.5c절 MED57). EditorMaterial 모듈이 등록한다.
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
    // 고른 노드와 관련 없는 노드를 흐리게 한다(13.3절 — UE bHideUnrelatedNodes).
    ROCKS_PROPERTY(UserConfig) bool hideUnrelatedNodes = false;
    // 연결 없는 핀을 숨긴다(13.3절 MED63).
    ROCKS_PROPERTY(UserConfig) bool hideUnconnectedPins = false;
    // 인스턴스 창이 지금 결과에 닿지 않는 파라미터도 보인다(15.5절 — UE
    // bShowAllMaterialParameters).
    ROCKS_PROPERTY(UserConfig) bool showInactiveParameters = false;
    // 인스턴스 창이 덮은 파라미터만 보인다(15.5절 — UE bShowOnlyOverrides).
    ROCKS_PROPERTY(UserConfig) bool showOnlyOverriddenParameters = false;

    // UI 머티리얼의 평면 미리보기다(12.5c절). 크기, 배경 종류, 경계선은 창을 열 때의 처음 값이고
    // 색과 바둑판은 열린 창이 바로 따라간다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Default Preview Width", Min = 1, Max = 4096,
                   Help = "The width of the preview when the editor of a User Interface material "
                          "opens.")
    int32 flatPreviewWidth = MaterialFlatDefaultSize;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Default Preview Height", Min = 1, Max = 4096,
                   Help = "The height of the preview when the editor of a User Interface material "
                          "opens.")
    int32 flatPreviewHeight = MaterialFlatDefaultSize;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Background Type",
                   Help = "What is drawn behind the preview when its editor opens.")
    MaterialPreviewBackground flatBackground = MaterialPreviewBackground::SolidColor;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Background Color")
    Color flatBackgroundColor{0, 0, 0, 255};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Checker Color One")
    Color flatCheckerColorOne{128, 128, 128, 255};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Checker Color Two")
    Color flatCheckerColorTwo{64, 64, 64, 255};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Checker Size", Min = 2, Max = 4096,
                   Help = "The width of the checkerboard pattern, which is two squares wide.")
    int32 flatCheckerSize = MaterialCheckerDefaultSize;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Show Border",
                   Help = "Draw a line around the preview when its editor opens.")
    bool flatShowsBorder = false;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "User Interface Domain",
                   DisplayName = "Border Color")
    Color flatBorderColor{255, 255, 255, 255};
};

} // namespace rocks::editor
