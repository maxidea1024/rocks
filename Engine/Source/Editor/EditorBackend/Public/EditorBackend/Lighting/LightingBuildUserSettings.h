#pragma once

#include <Meta/Annotations.h>
#include <StaticLightingTypes/LightBakeQuality.h>

namespace rocks::editor {

// 조명 굽기의 편집기 사용자 설정이다(Docs/Design/Ignis 14.16.7절 — UE
// EditorPerProjectUserSettings의 [LightingBuildOptions]). Editor branch의 설정 struct이고 값은
// 사용자 층에 저장된다. EditorFramework 모듈이 등록한다. 셸의 Build 메뉴가 quality,
// showPreview, followEdits, showProgressBars를 읽고 쓰고, 레벨 viewport가 showUnbuiltMessage를
// 따른다.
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

    // 굽는 중의 조명을 레벨 viewport에 보인다. 켠 채 시작한 굽기만 보일 것이 있다. 굽는 동안 끄면
    // 앞의 조명으로 돌아가고, 다시 켜면 그동안 나아진 그림이 바로 보인다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Build", DisplayName = "Preview While Building",
                   Help = "Whether the level viewport shows the lighting while it is being built. "
                          "If this is off when a build starts, that build has no preview.")
    bool showPreview = true;

    // 굽는 동안 레벨이나 쓰는 에셋을 고치면 고친 장면으로 다시 굽는다. 처음부터 다시 하므로 오래
    // 걸리는 굽기에서는 끈다. 미리보기가 꺼져 있으면 따라가지 않는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Build", DisplayName = "Update While Editing",
                   Help = "Whether a lighting build starts over with the new scene when you edit "
                          "the level during the build. This needs Preview While Building.")
    bool followEdits = true;

    // 미리보기의 라이트맵마다 얼마나 구웠는지 초록 막대로 보인다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Build", DisplayName = "Show Progress Bars",
                   Help = "Whether the preview draws a green bar on each lightmap that shows how "
                          "much of it is done.")
    bool showProgressBars = true;

    // 다시 구워야 할 물체가 있으면 viewport 왼쪽 위에 그 수를 보인다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Viewport",
                   DisplayName = "Show Unbuilt Lighting Message",
                   Help = "Whether the level viewport shows how many objects need their lighting "
                          "rebuilt.")
    bool showUnbuiltMessage = true;
};

} // namespace rocks::editor
