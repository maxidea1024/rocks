#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderStaticLightingDesc.h>

#include "MaterialSceneDecals.h"

// 장면 LM(구운 라이트맵 — Docs/Design/Renderer 30.6.5절 RS7e1)이다. 장면 SC와 같은 카메라와 벽
// 둘(M_LitConstant)에서 왼쪽은 고품질, 오른쪽은 저품질 계수를 읽는다. 첫 프레임은 태양이 직접광을
// 구운 표시를 달아 벽에 라이트맵만 남고, 화소를 CPU
// 디코딩(StaticLighting/Lightmap/LightmapDecode.h)과 대조한다. 둘째 프레임은 voxel 확산 GI를 켜
// 라이트맵이 꺼지는지 본다. voxel 설정이 잘못돼 GI를 그리지 못하면 라이트맵이 남아야 한다. 셋째
// 프레임은 라이트맵 없이 다시 놓고 표시를 지워 태양이 벽을 비춘다.
namespace sandbox {

enum class LightmapSceneFrame : rocks::uint8 {
    Baked,
    BakedWithVoxelGi,
    Unbaked,
    Count
};

inline constexpr rocks::uint32 LightmapSceneFrameCount =
    static_cast<rocks::uint32>(LightmapSceneFrame::Count);

// 둘째 프레임에서 라이트맵 화소가 어떻게 되는가다(30.6.5절).
enum class LightmapSceneVoxelGi : rocks::uint8 {
    // voxel GI가 확산 간접광을 맡아 라이트맵이 꺼진다.
    ReplacesLightmap,
    // voxel GI를 그리지 못하거나(잘못된 설정, 장치 능력) 라이트맵 화소가 읽지 않아(GLES
    // Forward+) 그대로 남는다.
    KeepsLightmap
};

// 0은 왼쪽 벽(고품질), 1은 오른쪽 벽(저품질)이다.
inline constexpr rocks::uint32 LightmapSceneSideCount = 2;
// atlas 가로와 세로(색 절반 + 방향 절반)다.
inline constexpr rocks::uint32 LightmapSceneAtlasSize = 16;

// 두 벽이 같이 쓰는 계수 텍스처 texel이다(품질마다 되돌리기 쌍이 다르다). 벽이 쓰는 자리 밖은 다른
// 값이라 자리 계산이 틀리면 색이 달라진다.
bool FillLightmapSceneTexels(rocks::Array<rocks::Color>& texels) noexcept;
// atlas는 호출자가 채운다.
rocks::render::RenderStaticLightingDesc LightmapSceneLighting(rocks::uint32 side) noexcept;
rocks::render::RenderLightDesc LightmapSceneSun(LightmapSceneFrame frame) noexcept;

// frames는 프레임마다의 장면 색(RGBA16F, SpecifiedCaptureSceneSize)이다.
void CheckLightmapScene(const rocks::Array<rocks::Array<rocks::uint8>>& frames,
                        LightmapSceneVoxelGi voxelGi, DecalCheck check) noexcept;

} // namespace sandbox
