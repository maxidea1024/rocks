#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리타깃 편집기가 두 캐릭터를 보이는 방법이다(Docs/Design/PoseRetarget 7.2절 — UE UIKRetargeter의
// 미리 보기 칸). 화면에만 쓴다. 리타깃의 결과와 내보낸 클립은 바뀌지 않는다.
ROCKS_STRUCT()
struct PoseRetargetPreview {
    ROCKS_GENERATED_BODY()

    // 두 메시를 놓는 자리다.
    ROCKS_PROPERTY(Edit, Category = "Preview Offset", Units = "Centimeters",
                   DisplayName = "Source Mesh Offset")
    Vec3 sourceOffset = Vec3::Zero();
    ROCKS_PROPERTY(Edit, Category = "Preview Offset", Units = "Centimeters",
                   DisplayName = "Target Mesh Offset")
    Vec3 targetOffset = Vec3::Zero();
    // 크기가 아주 다른 두 메시를 나란히 보려고 대상을 키우거나 줄인다.
    ROCKS_PROPERTY(Edit, Category = "Preview Offset", Min = 0.0001, SliderMin = 0.01,
                   SliderMax = 10, DisplayName = "Target Mesh Scale")
    float targetScale = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "Preview Visibility", DisplayName = "Show Source Mesh")
    bool showsSourceMesh = true;
    ROCKS_PROPERTY(Edit, Category = "Preview Visibility", DisplayName = "Show Target Mesh")
    bool showsTargetMesh = true;
    // viewport가 본을 그리고 있을 때만 보인다.
    ROCKS_PROPERTY(Edit, Category = "Preview Visibility", DisplayName = "Show Source Skeleton")
    bool showsSourceSkeleton = true;
    ROCKS_PROPERTY(Edit, Category = "Preview Visibility", DisplayName = "Show Target Skeleton")
    bool showsTargetSkeleton = true;

    // 참이면 뼈대를 아래의 색 하나로 그린다.
    ROCKS_PROPERTY(Edit, Category = "Skeleton Color Override",
                   DisplayName = "Override Source Skeleton Color")
    bool overridesSourceColor = false;
    ROCKS_PROPERTY(Edit, Category = "Skeleton Color Override", EnableIf = "overridesSourceColor",
                   DisplayName = "Source Override Color")
    LinearColor sourceColor = LinearColor::Blue();
    ROCKS_PROPERTY(Edit, Category = "Skeleton Color Override",
                   DisplayName = "Override Target Skeleton Color")
    bool overridesTargetColor = false;
    ROCKS_PROPERTY(Edit, Category = "Skeleton Color Override", EnableIf = "overridesTargetColor",
                   DisplayName = "Target Override Color")
    LinearColor targetColor = LinearColor::Red();

    // 루트를 잠근 클립도 미리 보기에서는 루트가 움직인다.
    ROCKS_PROPERTY(Edit, Category = "Root Lock Settings",
                   DisplayName = "Ignore Root Lock in Preview")
    bool ignoresRootLock = true;

    // step이 쓰는 목표와 방향을 viewport에 그린다.
    ROCKS_PROPERTY(Edit, Category = "Debug Settings", DisplayName = "Debug Draw")
    bool showsDebug = true;
    // step마다 걸린 시간을 재어 Step Stack에 보인다.
    ROCKS_PROPERTY(Edit, Category = "Debug Settings", DisplayName = "Profile Steps")
    bool timesSteps = false;
};

} // namespace rocks
