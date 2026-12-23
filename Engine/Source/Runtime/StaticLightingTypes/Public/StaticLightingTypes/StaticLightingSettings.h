#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 정적 조명의 프로젝트 설정이다(Docs/Design/Ignis 14.15.3절, 결정 IGD96). 값은 프로젝트의
// Config/Engine.json5에 저장된다. 굽기와 렌더러가 같은 값을 읽는다.
//
// 예: 설정 문맥에서 읽는다(등록되지 않았으면 nullptr다).
//   const auto* settings = static_cast<const StaticLightingSettings*>(
//       context.FindSettings(GeneratedType<StaticLightingSettings>::Id()));
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "StaticLighting"),
             DisplayName = "Static Lighting", Help = "Static lighting settings.")
struct StaticLightingSettings {
    ROCKS_GENERATED_BODY()

    // 방향이 없는 LQ 라이트맵도 만들고 읽는지다(UE r.SupportLowQualityLightmaps). 모바일 렌더러가
    // 쓴다. 끄면 라이트맵의 크기와 잡음 제거 시간이 준다. 이미 구운 라이트맵은 다시 구워야 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Lightmaps",
                   Help = "Bakes low quality lightmaps, which the mobile renderer needs. Bake "
                          "lighting again after changing this.")
    bool supportLowQualityLightmaps = true;
};

} // namespace rocks
