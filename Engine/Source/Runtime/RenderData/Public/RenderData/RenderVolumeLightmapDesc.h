#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderVolumeLightmapStatus.h>

// 장면의 볼륨 라이트맵이다(Docs/Design/Renderer 30.6.10절 RS7e4, Docs/Design/Ignis 9.5절 — UE
// FPrecomputedVolumetricLightmap). 장면마다 바탕(주 Level) 하나와 조각(다른 Level) 여럿이다.
// 렌더러가 조각의 벽돌을 바탕의 색인에 합친다. 굽는 중의 미리보기 바탕(isPreview)은 따로 더한다.
//
// 사용 예(게임 lane):
//   render::RenderVolumeLightmapAdd add;
//   add.id = volumeId;
//   add.desc.bounds = data.bounds;
//   ...
//   add.desc.status = &entry.status;
//   changes.volumeLightmapAdds = Span<const render::RenderVolumeLightmapAdd>(&add, 1);
//   ... status가 Ready가 된 뒤, 광원과 인스턴스를 바꾸는 packet에
//   const render::RenderVolumeLightmapUse use{volumeId, true};
//   changes.volumeLightmapUses = Span<const render::RenderVolumeLightmapUse>(&use, 1);
namespace rocks::render {

// SH 계수 1–8의 층 수다(색 채널마다 둘 — VolumeLightmapShLayerCount와 같다).
inline constexpr uint32 RenderVolumeLightmapShLayerCount = 6;

// 벽돌 층 하나의 byte다(x가 가장 빠르고 그다음 y, z). 비면 없는 층이다.
struct RenderVolumeLightmapLayer {
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    Span<const uint8> texels;
};

// 볼륨 라이트맵 하나다. Span의 메모리는 packet이 적용될 때까지만 산다(렌더러가 복사한다).
//
// indirection과 subLevelBrickPositions 가운데 하나만 채운다: 색인이 있으면 바탕, 색인 자리가
// 있으면 조각이다. 조각의 bounds, indirectionDimensions, brickSize는 바탕과 같아야 한다.
struct RenderVolumeLightmapDesc {
    // 볼륨이 덮는 월드 범위(cm)다.
    Box<double> bounds;
    IntVec3 indirectionDimensions;
    // 바탕의 색인이다: 칸마다 4 byte(벽돌 x, y, z, 벽돌이 덮는 칸 수).
    Span<const uint8> indirection;
    // 조각의 벽돌마다 바탕 색인의 칸이다. 벽돌 i는 atlas에서 x, y, z 순으로 i번째 벽돌이다.
    Span<const IntVec3> subLevelBrickPositions;
    // 스트리밍 셀의 조각이다. 나누기 전에는 바탕의 벽돌이었으므로 다른 조각과 겹친 칸은 켠 차례와
    // 상관없이 다른 조각이 이긴다. 바탕이면 거짓이다.
    bool isCell = false;
    // 굽는 중의 미리보기 바탕이다(Docs/Design/Ignis 14.20.6절). 장면의 바탕 수에 세지 않아 게시된
    // 바탕이 있어도 올라가고, 여럿을 올려 둘 수 있다. 켜져 있는 동안 게시된 바탕과 조각을 대신한다.
    // 하나를 켜면 켜져 있던 다른 미리보기는 꺼진다. 조각이면 거짓이다.
    bool isPreview = false;
    // 벽돌 한 변의 칸 수다(1–8, atlas에서는 테두리 하나가 더해진다).
    int32 brickSize = 0;
    // 벽돌 atlas의 texel 차원이다(축마다 brickSize + 1의 배수).
    IntVec3 brickDataDimensions;
    // RG11B10Ufloat이고 반드시 있다.
    RenderVolumeLightmapLayer ambientVector;
    // BGRA8Unorm이나 RGBA8Unorm이고 모두 있다.
    RenderVolumeLightmapLayer shCoefficients[RenderVolumeLightmapShLayerCount];
    // BGRA8Unorm이나 RGBA8Unorm이다. 없으면 가림 없는 위쪽이다.
    RenderVolumeLightmapLayer skyBentNormal;
    // R8Unorm이다. 없으면 1이다.
    RenderVolumeLightmapLayer directionalLightShadowing;
    // 상태를 게시할 칸이다(null이면 게시하지 않는다). 수명은 그 타입의 규칙이다.
    RenderVolumeLightmapStatus* status = nullptr;

    bool IsBase() const noexcept {
        return subLevelBrickPositions.IsEmpty();
    }
};

struct RenderVolumeLightmapAdd {
    RenderVolumeLightmapId id;
    RenderVolumeLightmapDesc desc;
};

// 볼륨을 켜거나 끈다. 켜려면 상태가 Ready여야 한다. 구운 결과를 쓰기 시작하는 광원·인스턴스
// 변경과 같은 packet에 싣는다.
struct RenderVolumeLightmapUse {
    RenderVolumeLightmapId id;
    bool used = false;
};

} // namespace rocks::render
