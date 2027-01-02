#pragma once

#include <Base/Types.h>
#include <RenderData/RenderStaticLightingDesc.h>
#include <RenderData/SceneChangeList.h>

namespace rocks {

// 렌더 인스턴스 하나가 쓰는 구운 조명이다(Docs/Design/Renderer 30.6.11절 RS7e1). desc.atlas가
// null이면 라이트맵이 없다.
struct RenderSceneInstanceLighting {
    // 값이 나온 조명 자료의 판이다(LightmapInstanceFound::serial, 없으면 0).
    uint64 serial = 0;
    render::RenderStaticLightingDesc desc;
    // 쓰는 구운 결과에 이 컴포넌트의 유효한 항목이 있다. 라이트맵이 없어도(desc.atlas가 null)
    // 굽기에서 빛을 가렸으면 참이다(30.6.6절 RS7e2c).
    bool isBaked = false;
    // 정적 그림자로 다루지 않는다. 인스턴스 정적 메시만 쓴다(Ignis 14.8.12절): 굽지 않는
    // 컴포넌트이거나 구운 그림자에 없는 인스턴스가 있으면 참이고, 이때 isBaked는 거짓이다.
    bool isMovingCaster = false;
    // 라이트맵이 없을 때 구우면 받을 라이트맵이다(Ignis 14.19.3절). 편집기가 질의를 준 World에만
    // 있다.
    render::RenderUnbuiltLightmapDesc unbuilt;

    // 그림자를 드리우는 정적 물체의 행에 실을 RenderInstanceFlags 비트다(30.6.6절 RS7e2c).
    uint32 CasterFlags() const noexcept {
        return (isMovingCaster ? 0u : render::RenderInstanceCastsStaticShadow) |
               (isBaked ? render::RenderInstanceBakedOccluder : 0u);
    }

    // 인스턴스를 다시 만들지 않아도 되는가다. 판과 atlas가 같으면 같은 컴포넌트의 나머지 값도 같다.
    bool IsSame(const RenderSceneInstanceLighting& other) const noexcept {
        return serial == other.serial && desc.atlas == other.desc.atlas &&
               isBaked == other.isBaked && isMovingCaster == other.isMovingCaster &&
               unbuilt == other.unbuilt;
    }
};

} // namespace rocks
