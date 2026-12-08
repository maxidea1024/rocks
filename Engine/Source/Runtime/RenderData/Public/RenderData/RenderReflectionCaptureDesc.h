#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>

// 장면 반사 capture 기술이다(Docs/Design/Renderer 30.3절 RS7b — UE FReflectionCaptureProxy의
// 셰이딩·capture 몫). 게임 lane이 컴포넌트에서 읽어 보낸다. 렌더러는 CapturedScene capture를 실행
// 중에 찍는다(장면에 들어오거나 값이 바뀔 때).
namespace rocks::render {

// capture 모양이다(값은 셰이더 shape 번호 — UE EReflectionCaptureShape의 Sphere·Box 순서와 같다).
enum class RenderReflectionCaptureShape : uint8 {
    Sphere = 0,
    Box = 1
};

// capture 원천이다(UE EReflectionSourceType — 30.3절 RS7b5).
enum class RenderReflectionCaptureSource : uint8 {
    // 장면을 찍는다.
    CapturedScene = 0,
    // 지정 cube를 쓴다(cubemap).
    SpecifiedCubemap = 1
};

struct RenderReflectionCaptureDesc {
    RenderReflectionCaptureShape shape = RenderReflectionCaptureShape::Sphere;
    // 컴포넌트 위치(world cm)다.
    Vec3d position;
    // capture 시점과 셰이딩 투영 원점의 이동(world 축 cm — UE CaptureOffset)이다. capture 시점 =
    // position + captureOffset.
    Vec3d captureOffset;
    // 영향 반경(cm, > 0 — Sphere는 influenceRadius, Box는 |scale|, UE
    // GetInfluenceBoundingRadius)이다.
    double influenceRadius = 0.0;
    // world 변위 → 상자 공간([-1, 1]³ — 이동 없는 회전·scale 행렬의 역, UE BoxTransform)이다. 행
    // 벡터 규약(v · worldToBox)이다. Sphere는 쓰지 않는다.
    Mat4d worldToBox = Mat4d::Identity();
    // 상자 scale(cm — UE BoxScales.xyz)과 경계 전환 거리(cm, ≥ 0 — UE BoxTransitionDistance)다.
    Vec3d boxScales{1.0, 1.0, 1.0};
    double boxTransitionDistance = 0.0;
    // 반사 밝기 배율(≥ 0 — UE Brightness)이다.
    double brightness = 1.0;
    RenderReflectionCaptureSource source = RenderReflectionCaptureSource::CapturedScene;
    // 지정 cube와 그 Z축 회전(도)이다(RenderSkyLightDesc::cubemap과 같은 규칙 — null이면
    // SpecifiedCubemap capture는 기여하지 않는다, 30.3절 RS7b5a).
    RenderTextureRef cubemap;
    // 지정 cube GPU 텍스처의 mip 수(렌더 그래프 import 선언 — 쿠킹 mip 수 − 건너뛴 선택 mip 수,
    // 30.3절 RS7b5b)다. cubemap이 null이면 0이다.
    uint32 cubemapMips = 0;
    double sourceCubemapAngle = 0.0;
};

struct RenderReflectionCaptureAdd {
    RenderReflectionCaptureId id;
    RenderReflectionCaptureDesc desc;
};

// 값 교체다(변환 포함 전체 desc — 다시 찍는다).
struct RenderReflectionCaptureUpdate {
    RenderReflectionCaptureId id;
    RenderReflectionCaptureDesc desc;
};

} // namespace rocks::render
