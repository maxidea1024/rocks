#pragma once

#include <RenderData/RenderIds.h>

// subsurface profile 기술이다(Docs/Design/Renderer 32.6.5절 RS9b1b). 게임 lane이 SubsurfaceProfile
// 에셋 값을 profile 추가·갱신 명령으로 넘기고, 렌더러가 profile 표 행(atlas 행·GBuffer D 번호)을
// 정한다. RenderData는 MaterialSchema에 의존할 수 없으므로 값 타입은 전방 선언으로만 받는다.
//
// 수명: settings는 packet 동안만 빌린다(렌더러가 적용 때 복사한다).
//
// 사용 예(게임 lane):
//   render::RenderSubsurfaceProfileAdd add;
//   add.id = profileId;
//   add.desc.settings = &profileAsset.settings;
namespace rocks::material {

struct SubsurfaceProfileSettings;

} // namespace rocks::material

namespace rocks::render {

struct RenderSubsurfaceProfileDesc {
    // profile 값이다(null이면 그 change는 InvalidArgument).
    const material::SubsurfaceProfileSettings* settings = nullptr;
};

struct RenderSubsurfaceProfileAdd {
    RenderSubsurfaceProfileId id;
    RenderSubsurfaceProfileDesc desc;
};

// 값 교체다(행은 그대로 — atlas는 그 행만 다시 만든다).
struct RenderSubsurfaceProfileUpdate {
    RenderSubsurfaceProfileId id;
    RenderSubsurfaceProfileDesc desc;
};

} // namespace rocks::render
