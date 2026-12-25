#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 쓰는 라이트맵이 없는 정적 메시 컴포넌트가 구우면 받을 라이트맵의 크기를 답하는 함수다
// (Docs/Design/Ignis 14.19.3절). 굽는 규칙은 에디터 모듈에 있으므로 편집기가 World마다
// RenderSceneSubsystem::SetUnbuiltLightmapQuery로 준다. 편집 보기 모드 Lightmap Density만 쓴다.
//
// 사용 예(편집기 셸):
//   RenderUnbuiltLightmapQuery query;
//   query.context = &provider;
//   query.find = [](void* context, World& world, ObjectHandle component) noexcept {
//       return FindUnbuiltLightmapResolution(world, *static_cast<IgnisValidityProvider*>(context),
//                                            component);
//   };
//   scene->SetUnbuiltLightmapQuery(query);
struct RenderUnbuiltLightmapQuery {
    // 여백을 뺀 한 변의 texel 수다(라이트맵을 받지 않으면 0,
    // render::RenderUnbuiltLightmapMaxResolution 이하). 게임 lane의 장면 갱신 안에서 부르므로
    // World를 바꾸지 않는다. null이면 모두 0이다.
    using FindFunction = uint32 (*)(void* context, World& world, ObjectHandle component) noexcept;

    FindFunction find = nullptr;
    // find가 받는 값이다. 질의를 걸어 둔 동안 산다.
    void* context = nullptr;
};

} // namespace rocks
