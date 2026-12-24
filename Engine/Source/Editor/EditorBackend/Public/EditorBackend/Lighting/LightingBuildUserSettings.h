#pragma once

#include <Meta/Annotations.h>
#include <StaticLightingTypes/LightBakeQuality.h>

namespace rocks::editor {

// 조명 굽기의 편집기 사용자 설정이다(Docs/Design/Ignis 14.16.7절 — UE
// EditorPerProjectUserSettings의 [LightingBuildOptions]). Editor branch의 설정 struct이고 값은
// 사용자 층에 저장된다. EditorFramework 모듈이 등록한다. 셸의 Build 메뉴가 quality를 읽고 쓰고,
// 레벨 viewport가 showUnbuiltMessage를 따른다.
//
// 예:
//   const auto* lighting = static_cast<const LightingBuildUserSettings*>(
//       config.FindSettings(GeneratedType<LightingBuildUserSettings>::Id()));
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "LightingBuild"), DisplayName = "Lighting Build",
             Help = "How the editor builds lighting.")
struct LightingBuildUserSettings {
    ROCKS_GENERATED_BODY()

    // Build Lighting이 쓰는 품질이다. 레벨의 LightBakeWorldSettings::quality 대신 쓴다. 레벨 파일은
    // 바꾸지 않는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Build", DisplayName = "Lighting Quality",
                   Help = "The quality of the lighting built in the editor. Higher qualities take "
                          "longer.")
    LightBakeQuality quality = LightBakeQuality::Preview;

    // 다시 구워야 할 물체가 있으면 viewport 왼쪽 위에 그 수를 보인다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Viewport",
                   DisplayName = "Show Unbuilt Lighting Message",
                   Help = "Whether the level viewport shows how many objects need their lighting "
                          "rebuilt.")
    bool showUnbuiltMessage = true;
};

} // namespace rocks::editor
