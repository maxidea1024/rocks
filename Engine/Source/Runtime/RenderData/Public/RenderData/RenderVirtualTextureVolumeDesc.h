#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RuntimeVirtualTextureValues.h>

namespace rocks::render {

// 타일 수를 줄이는 CVar(render.virtual_texture.tile_count_bias_0–2)의 수다.
inline constexpr uint8 VirtualTextureScalabilityGroupCount = 3;
// 볼륨이 그 CVar를 쓰지 않는다.
inline constexpr uint8 NoVirtualTextureScalabilityGroup = 0xFF;

// 런타임 가상 텍스처 하나를 세계의 어디에 펼치는지다(Docs/Design/VirtualTexture 5.3절, UE
// FRuntimeVirtualTextureSceneProxy). 게임 lane이 VirtualTextureVolumeComponent에서 읽어 보낸다.
// 타일 수와 높이 범위는 렌더러가 이 값에서 구한다.
//
// 예(원점에서 200 m × 200 m를 덮고 높이 100 m를 담는다):
//   RenderVirtualTextureVolumeDesc desc;
//   desc.texture = RenderVirtualTextureId{texture};
//   desc.localToWorld.scale = Vec3d(20000.0, 20000.0, 10000.0);
//   desc.order = 1;
struct RenderVirtualTextureVolumeDesc {
    // 이 볼륨이 담는 가상 텍스처다. 머티리얼과 물체가 같은 id로 찾는다. null이면 안 된다.
    RenderVirtualTextureId texture;
    // 에셋의 값이다. CheckRuntimeVirtualTexture를 지나야 한다.
    RuntimeVirtualTextureValues values;
    // 로컬 [0, 1]³ 상자 → 세계 변환이다. 로컬 X가 U, Y가 V, Z가 그릴 깊이다. 유한해야 한다. 크기가
    // 0 이하인 축이 있으면 이 볼륨을 쓰지 않는다.
    Transform localToWorld;
    // 등록한 차례다(장면 안에서 겹치지 않는 1 이상의 수). 같은 texture를 여럿이 담으면 큰 쪽을
    // 쓴다.
    uint64 order = 0;
    // 타일 수를 줄이는 CVar의 번호다(0–2이거나 NoVirtualTextureScalabilityGroup).
    uint8 scalabilityGroup = NoVirtualTextureScalabilityGroup;
    // 이 가상 텍스처에 그리는 물체를 주 pass에서 뺄 수 있는지다(8.2절).
    bool hidePrimitives = false;
    // Polyte를 쓸 때만 만든다.
    bool polyteOnly = false;
};

struct RenderVirtualTextureVolumeAdd {
    RenderVirtualTextureVolumeId id;
    RenderVirtualTextureVolumeDesc desc;
};

// 값 교체다(변환도 이것으로 보낸다). texture와 order는 추가할 때와 같아야 한다.
struct RenderVirtualTextureVolumeUpdate {
    RenderVirtualTextureVolumeId id;
    RenderVirtualTextureVolumeDesc desc;
};

} // namespace rocks::render
