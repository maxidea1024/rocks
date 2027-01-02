#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 회전 격자의 각도를 고르는 목록이다(UE ERotationGridMode).
ROCKS_ENUM()
enum class EditorViewportRotationGridMode : uint8 {
    Common ROCKS_ENUMERATOR(DisplayName = "Rotation Increment") = 0,
    DivisionsOf360 ROCKS_ENUMERATOR(DisplayName = "Divisions of 360") = 1
};

// 편집 viewport의 조작과 스냅 사용자 설정이다(Docs/Design/RocksStrata 37.15절 2·42.11절 1 — UE
// ULevelEditorViewportSettings). Editor branch의 설정 struct라 Editor Preferences의 Viewports 절에
// 서고, 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다. 모든 viewport가
// 함께 쓴다. EditorViewport 모듈이 등록한다. 스냅 값은 EditorViewportSnapping으로 읽고 쓴다.
//
// 절 이름은 저장한 값을 가리키므로 바꾸지 않는다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "LevelViewportControls"),
             DisplayName = "Viewports",
             Help = "How the mouse and keyboard move viewport cameras, and how dragged objects "
                    "snap.")
struct EditorViewportSettings {
    ROCKS_GENERATED_BODY()

    // 격자 목록은 UE 기본 값으로 시작한다(메모리가 모자라면 빈 목록이고 그 스냅은 맞추지 않는다).
    explicit EditorViewportSettings(Allocator& allocator) noexcept;

    // 가운데 끌기 반전이다(UE bInvertMiddleMousePan — 기본 꺼짐). 켜면 원근 가운데 끌기(Alt 없음)의
    // 평행 이동이 반대 방향이다(Alt + 가운데 orbit 평행 이동은 그대로).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Controls", DisplayName = "Invert Middle Mouse Pan",
                   Help = "Invert the direction of middle mouse panning in viewports.")
    bool invertMiddleMousePan = false;

    // 이동 격자로 2의 거듭제곱 목록을 쓴다(UE bUsePowerOf2SnapSize).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping",
                   DisplayName = "Use Power of Two Snap Size",
                   Help = "Use power of two grid sizes (1, 2, 4, 8, ...) instead of decimal grid "
                          "sizes.")
    bool powerOfTwoLocationGrid = false;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping",
                   DisplayName = "Enable Grid Snapping",
                   Help = "Snap the positions of dragged objects to the grid.")
    bool snapLocation = true;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping",
                   DisplayName = "Enable Rotation Snapping",
                   Help = "Snap the rotations of dragged objects to the grid.")
    bool snapRotation = true;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping",
                   DisplayName = "Enable Scale Snapping",
                   Help = "Snap the sizes of dragged objects to the grid.")
    bool snapScale = true;
    // 격자 목록이다(cm, 도, 비). 고른 값은 아래의 번호다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping", DisplayName = "Decimal Grid Sizes",
                   Help = "Grid sizes for moving objects, in centimeters.")
    Array<float> locationGridSizes;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping",
                   DisplayName = "Power of Two Grid Sizes",
                   Help = "Power of two grid sizes for moving objects, in centimeters.")
    Array<float> powerOfTwoLocationGridSizes;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping",
                   DisplayName = "Common Rotation Grid Sizes",
                   Help = "Angles for rotating objects, in degrees.")
    Array<float> rotationGridAngles;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping",
                   DisplayName = "Divisions of 360 Rotation Grid Sizes",
                   Help = "Angles that divide a full turn evenly, in degrees.")
    Array<float> rotationDivisionAngles;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Grid Snapping", DisplayName = "Scaling Grid Sizes",
                   Help = "Steps for scaling objects.")
    Array<float> scaleGridSizes;

    // 툴바가 바꾸는 값이다(설정 화면에는 나오지 않는다 — UE도 같다). 번호가 목록을 벗어나면 가까운
    // 끝 값을 쓴다.
    ROCKS_PROPERTY(UserConfig) int32 locationGridIndex = 2;
    ROCKS_PROPERTY(UserConfig) int32 rotationGridIndex = 1;
    ROCKS_PROPERTY(UserConfig) int32 scaleGridIndex = 3;
    ROCKS_PROPERTY(UserConfig)
    EditorViewportRotationGridMode rotationGridMode = EditorViewportRotationGridMode::Common;
    // 축마다 크기가 다른 물체의 비를 지킨다(UE PreserveNonUniformScale).
    ROCKS_PROPERTY(UserConfig) bool preserveNonUniformScale = true;
    // 표면 스냅과, 면에서 띄우는 거리(cm), 회전을 면의 법선에 맞추는가다(UE SnapToSurface).
    ROCKS_PROPERTY(UserConfig) bool snapToSurface = false;
    ROCKS_PROPERTY(UserConfig) float surfaceOffset = 0.0f;
    ROCKS_PROPERTY(UserConfig) bool rotateToSurface = true;
    // Actor 스냅과 그 거리의 비다(UE bEnableActorSnap·ActorSnapScale).
    ROCKS_PROPERTY(UserConfig) bool snapToActors = false;
    ROCKS_PROPERTY(UserConfig) float actorSnapScale = 1.0f;
    ROCKS_PROPERTY(UserConfig) bool snapToVertices = false;
    // 기즈모 축의 크기 비다(UE TransformGizmoSize).
    ROCKS_PROPERTY(UserConfig) float gizmoScale = 1.0f;
};

} // namespace rocks::editor
