#pragma once

#include <Base/Types.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/ShadowCasterRules.h>

// 광원이 만드는 그림자의 규칙이다(Docs/Design/Renderer 30.6.6절 표). 굽기 결과가 있는지, 그림자
// 채널을 받았는지, 무엇이 그림자를 드리우는지로 mask와 동적 그림자를 정한다. 그림자 view 만들기와
// 광원 데이터 묶기가 같은 함수를 쓴다. UE ShadowSetup.cpp:6421–6491과 같다.
//
// 사용 예:
//   const LightShadowRule rule = ResolveLightShadowRule(lights.Desc(row), settings.unbuilt,
//                                                       view.readsStaticShadows);
//   if (rule.isDynamic) {
//       const RenderLightDesc sun = ApplyLightShadowRule(lights.Desc(row), rule);
//       ComputeCsmCascades(view, sun, settings, cascades);
//   }
namespace rocks::render {

// 굽지 않은 광원의 미리 보기 그림자 설정이다. 호스트는 render.shadow.unbuilt_* CVar로 채운다.
struct UnbuiltShadowSettings {
    // directional CSM의 거리(cm — UE r.Shadow.UnbuiltWholeSceneDynamicShadowRadius)와 단 수(UE
    // r.Shadow.UnbuiltNumWholeSceneDynamicShadowCascades)다. 광원의 값 대신 쓴다.
    float distance = 200000.0f;
    uint32 cascades = 4;
    // 에디터가 아닌 장면에서도 만드는가다(UE r.Shadow.UnbuiltPreviewInGame). 끄면 게임에서 굽지
    // 않은 정적 물체의 그림자가 빠지고, 굽지 않은 directional은 그림자를 만들지 않는다.
    bool previewInGame = true;
};

struct LightShadowRule {
    // 그림자 view를 만든다. local은 광원 타일, directional은 CSM이다.
    bool isDynamic = false;
    // 구운 그림자 mask를 읽는다(그 광원의 shadowMapChannel).
    bool usesMask = false;
    // directional CSM의 거리(cm)와 단 수다.
    double distance = 0.0;
    uint32 cascades = 0;
    // 동적 그림자가 빼는 물체다.
    UnbuiltCasterRule unbuiltCasters = UnbuiltCasterRule::Draw;

    // 그림자가 하나라도 있는가다(광원 데이터의 그림자 표지).
    bool CastsShadows() const noexcept {
        return isDynamic || usesMask;
    }
};

// 광원의 규칙이다. masksAvailable이 거짓이면 mask를 읽을 수 없는 view라, mask를 쓸 광원을 장면 전체
// 동적 그림자로 그린다. directional은 미리 보기 거리와 단 수를 쓴다.
ROCKS_RENDERER_API LightShadowRule ResolveLightShadowRule(const RenderLightDesc& light,
                                                          const UnbuiltShadowSettings& settings,
                                                          bool masksAvailable) noexcept;

// light의 castShadows와 directional CSM 값을 rule의 것으로 바꾼 사본이다. mask를 쓰지 않으면 채널을
// 지운다(광원 데이터의 채널 표지가 이 값이다).
ROCKS_RENDERER_API RenderLightDesc ApplyLightShadowRule(const RenderLightDesc& light,
                                                        const LightShadowRule& rule) noexcept;

} // namespace rocks::render
