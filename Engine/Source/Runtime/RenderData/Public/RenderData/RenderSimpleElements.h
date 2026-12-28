#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>

// 프레임 단순 요소(디버그·편집 표시 — Docs/Design/Renderer 39장 RS13, UE FSimpleElementCollector·
// FBatchedElements)다. 장면 상태가 아니라 RendererFramePacket에 프레임마다 싣는 집합이다(지속 선은
// 보내는 쪽이 매 프레임 다시 싣는다 — 39.2절).
//
// 사용 예(게임 lane — packet arena에 담는다):
//   const render::RenderSimpleLine lines[] = {{Vec3d(0, 0, 0), Vec3d(100, 0, 0),
//                                              render::RenderSimpleColor(255, 0, 0), 0.0f}};
//   render::RenderSimpleElementSet set;
//   set.lines = lines;
//   packet.simpleElements = Span<const render::RenderSimpleElementSet>(&set, 1);
namespace rocks::render {

// 수집이다(39.2절): 일반(모든 빌드 — 장면 pass), 디버그(디버그 그리기 빌드 — PC9b, Shipping은 일반
// 경로), 편집(에디터 view만 — PC9a).
enum class RenderSimpleElementCollection : uint8 {
    Normal,
    Debug,
    Editor
};

// 깊이 우선 그룹이다(UE SDPG_World·SDPG_Foreground): World는 장면 깊이로 가려지고 Foreground는 늘
// 위다.
enum class RenderDepthGroup : uint8 {
    World,
    Foreground
};

inline constexpr uint32 RenderSimpleElementCollectionCount = 3;
inline constexpr uint32 RenderDepthGroupCount = 2;

// sRGB 8비트 RGBA 색(UE FColor 값 — r | g << 8 | b << 16 | a << 24)이다.
constexpr uint32 RenderSimpleColor(uint8 r, uint8 g, uint8 b, uint8 a = 255) noexcept {
    return static_cast<uint32>(r) | (static_cast<uint32>(g) << 8) | (static_cast<uint32>(b) << 16) |
           (static_cast<uint32>(a) << 24);
}

// 선 하나다(끝점 world cm, 색, 두께 — 화면 픽셀, 0이면 1픽셀 선 primitive).
struct RenderSimpleLine {
    Vec3d start;
    Vec3d end;
    uint32 color = 0;
    float thickness = 0.0f;
    // 편집 hit proxy id(49.8절 SP-RN2c — UE PDI SetHitProxy)다. 0은 없음(hit proxy pass에 그리지
    // 않는다), 아니면 packet 안에서 호스트가 정한 [1, EditorPickMaxElementProxies] id다.
    uint32 hitProxy = 0;
    // 장치 깊이(0–1, 가까울수록 크다)에 더하는 값이다(39.5e절 RS13d2d — UE PDI DrawLine의
    // DepthBias). 면 위에 꼭 붙은 선이 가려지지 않게 한다. 예: 0.0001f.
    float depthBias = 0.0f;
};

// 점 하나다(위치 world cm, 색, 크기 — 화면 픽셀 정사각형 한 변, 1 이상).
struct RenderSimplePoint {
    Vec3d position;
    uint32 color = 0;
    float size = 1.0f;
    // 편집 hit proxy id(49.8절 SP-RN2c — UE PDI SetHitProxy)다. 0은 없음(hit proxy pass에 그리지
    // 않는다), 아니면 packet 안에서 호스트가 정한 [1, EditorPickMaxElementProxies] id다.
    uint32 hitProxy = 0;
};

// 삼각형 하나다(39.5d절 RS13d1 — 디버그 메시, UE DrawDebugMesh·DrawDebugSolidBox): world 꼭짓점
// 셋(cm), 꼭짓점 a·b·c의 색(sRGB — unlit 불투명, 양면, 사이는 보간 — 39.5f절)이다.
//
// 사용 예(한 색):
//   auto triangle = render::RenderSimpleTriangle::Solid(a, b, c, render::RenderSimpleColor(255, 0,
//                                                                                          0));
struct RenderSimpleTriangle {
    // 세 꼭짓점이 같은 색인 삼각형을 만든다.
    static RenderSimpleTriangle Solid(const Vec3d& a, const Vec3d& b, const Vec3d& c, uint32 color,
                                      uint32 hitProxy = 0) noexcept {
        return RenderSimpleTriangle{a, b, c, {color, color, color}, hitProxy};
    }

    Vec3d a;
    Vec3d b;
    Vec3d c;
    uint32 colors[3] = {};
    // 편집 hit proxy id(49.8절 SP-RN2c — UE PDI SetHitProxy)다. 0은 없음(hit proxy pass에 그리지
    // 않는다), 아니면 packet 안에서 호스트가 정한 [1, EditorPickMaxElementProxies] id다.
    uint32 hitProxy = 0;
};

// sprite 하나다(39.5c절 RS13c·39.5c2절 RS13c2 — UE DrawSprite·SE_BLEND_Masked): 위치 world cm,
// 텍스처(렌더 lane handle), UV 사각형, 카메라를 보는 사각형의 world 반 크기(sizeX 카메라
// 오른쪽·sizeY 카메라 위, cm, 0보다 큼 — UE SizeX·SizeY), 색(sRGB — 텍스처에 곱함), masked
// 기준값([0, 1] — 텍스처 알파 × 색 알파가 그보다 작으면 버림)이다. colorScale은 선형 색에 곱하는
// 배율(0 이상, 알파에는 곱하지 않음)로, 1보다 밝은 색을 낸다(39.5c3절 — UE billboard 선택 색).
// 예: 선형 (3, 1.5, 1)은 color에 (1, 0.5, 1/3)의 sRGB 값, colorScale에 3을 준다.
struct RenderSimpleSprite {
    Vec3d position;
    RenderTextureRef texture;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
    float sizeX = 1.0f;
    float sizeY = 1.0f;
    uint32 color = 0xFFFF'FFFFu;
    float maskReference = 0.5f;
    float colorScale = 1.0f;
    // 편집 hit proxy id(49.8절 SP-RN2c — UE PDI SetHitProxy)다. 0은 없음(hit proxy pass에 그리지
    // 않는다), 아니면 packet 안에서 호스트가 정한 [1, EditorPickMaxElementProxies] id다.
    uint32 hitProxy = 0;
};

// 집합 하나다. view가 null이면 packet의 모든 view에 그린다.
struct RenderSimpleElementSet {
    RenderSimpleElementCollection collection = RenderSimpleElementCollection::Normal;
    RenderDepthGroup group = RenderDepthGroup::World;
    ViewId view;
    Span<const RenderSimpleLine> lines;
    Span<const RenderSimplePoint> points;
    Span<const RenderSimpleSprite> sprites;
    Span<const RenderSimpleTriangle> triangles;
    // 이 집합의 삼각형이 같은 view·수집·깊이 그룹의 요소를 가리는가다(39.5f절 — 메시처럼 겹친
    // 삼각형을 그린 순서와 무관하게 앞의 것이 보이게 한다). Debug·Editor 수집의 Foreground에만
    // 쓴다. 다른 자리에 켜면 집합이 잘못된 것이라 그리지 않는다.
    bool occludesGroup = false;
    // 편집 hit proxy 그림도 메시 위에 덮는가다(49.8절 2 — UE View.TopBatchedViewElements). 화면이
    // 직접 그린 요소(편집기의 본·손잡이 — 화면에 보이는 대로 골라진다)가 켠다. 끄면 컴포넌트
    // 시각화처럼 메시에 가린 자리는 골라지지 않는다(UE SimpleElementCollector). Foreground에만
    // 쓴다. 다른 자리에 켜면 집합이 잘못된 것이라 그리지 않는다.
    bool hitProxyOnTop = false;
};

} // namespace rocks::render
