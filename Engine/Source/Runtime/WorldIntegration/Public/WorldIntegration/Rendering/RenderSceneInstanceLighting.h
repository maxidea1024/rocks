#pragma once

#include <Base/Types.h>
#include <RenderData/RenderStaticLightingDesc.h>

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
    // 라이트맵이 없을 때 구우면 받을 라이트맵이다(Ignis 14.19.3절). 편집기가 질의를 준 World에만
    // 있다.
    render::RenderUnbuiltLightmapDesc unbuilt;

    // 인스턴스를 다시 만들지 않아도 되는가다. 판과 atlas가 같으면 같은 컴포넌트의 나머지 값도 같다.
    bool IsSame(const RenderSceneInstanceLighting& other) const noexcept {
        return serial == other.serial && desc.atlas == other.desc.atlas &&
               isBaked == other.isBaked && unbuilt == other.unbuilt;
    }
};

} // namespace rocks
