#pragma once

#include <Base/Types.h>

// 그림자 view에 어느 물체를 그리는가의 규칙이다(Docs/Design/Renderer 30.6.6절 RS7e2c). 구운 그림자
// mask를 쓰는 광원은 이미 구운 물체와 나머지를 다른 그림자 view에 그린다.
//
// 사용 예:
//   if (CanCastShadow(scene.Flags(row), ShadowCasterSet::Unbaked, UnbuiltCasterRule::Draw)) {
//       // 이 물체를 그림자 view에 그린다.
//   }
namespace rocks::render {

enum class ShadowCasterSet : uint8 {
    // 모두다.
    All,
    // 그림자가 구운 결과에 없는 물체다(움직이는 물체, 굽지 않은 정적 물체, 지형).
    Unbaked,
    // 그림자가 구운 결과에 있는 물체다(RenderInstanceBakedOccluder).
    Baked
};

// 굽지 않은 그림자의 미리 보기를 끈 게임(UnbuiltShadowSettings::previewInGame 거짓)이 빼는
// 물체다(UE SceneCore.cpp:205–234).
enum class UnbuiltCasterRule : uint8 {
    // 빼지 않는다.
    Draw,
    // 정적 그림자를 드리우는데 굽지 않은 물체를 뺀다(광원은 구웠다).
    SkipUnbaked,
    // 정적 그림자를 드리우는 물체를 모두 뺀다(광원을 굽지 않았다).
    SkipStatic
};

// flags(RenderInstanceFlagBits)인 물체를 그리는가다. RenderInstanceCastShadow는 보지 않는다.
ROCKS_RENDERER_API bool CanCastShadow(uint32 flags, ShadowCasterSet casters,
                                      UnbuiltCasterRule unbuilt) noexcept;

} // namespace rocks::render
