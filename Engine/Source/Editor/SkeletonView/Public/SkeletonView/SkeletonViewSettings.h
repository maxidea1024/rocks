#pragma once

#include <Meta/Annotations.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/LocalAxesMode.h>

namespace rocks::editor {

// 스켈레톤 보기의 사용자 설정이다(Docs/Design/MeshEditor 17.2절 MXD40, UE UPersonaOptions). Editor
// branch의 설정 struct라 Editor Preferences에도 "Skeleton View" 절로 서고 바꾼 값은 사용자 층에
// 저장된다. SkeletonView 모듈이 등록한다. Skeleton 탭의 톱니 메뉴와 viewport의 Bones 메뉴도 같은
// 값을 고친다. 메시 편집기와 애니메이션 그래프 창이 같은 값을 쓴다.
//
// 사용 예:
//   const auto* view = static_cast<const SkeletonViewSettings*>(
//       config.FindSettings(GeneratedType<SkeletonViewSettings>::Id()));
//   const bool numbers = view != nullptr && view->showBoneIndex;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "SkeletonView"), DisplayName = "Skeleton View",
             Help = "How the skeletal mesh and animation editors show bones and sockets.")
struct SkeletonViewSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Skeleton Tree",
                   DisplayName = "Flatten Skeleton Hierarchy When Filtering",
                   Help = "Whether to keep the hierarchy or flatten it when searching for bones, "
                          "sockets etc.")
    bool flattenWhenFiltering = false;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Skeleton Tree",
                   DisplayName = "Hide Parents When Filtering",
                   Help = "Whether to hide parent items when filtering or to display them grayed "
                          "out.")
    bool hideParentsWhenFiltering = false;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Skeleton Tree", DisplayName = "Show Bone Index",
                   Help = "Whether to append the index of each bone to its name in the skeleton "
                          "tree.")
    bool showBoneIndex = false;
    // 그리는 본이다(17.5절 4).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Viewport", DisplayName = "Bone Drawing",
                   Help = "Which bones the viewport draws.")
    BoneDrawMode boneDrawMode = BoneDrawMode::Selected;
    // 소켓의 마름모와 축이다(17.5절 6).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Viewport", DisplayName = "Local Axes",
                   Help = "Which sockets show their hit point and local axes in the viewport.")
    LocalAxesMode localAxesMode = LocalAxesMode::All;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Viewport", DisplayName = "Multi-Color Bones",
                   Help = "Whether each bone that is not selected has its own color.")
    bool multiColorBones = false;
};

} // namespace rocks::editor
