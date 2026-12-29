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
    // 지정 cube GPU 텍스처의 mip 수다(RenderSkyLightDesc::cubemapMips와 같다 — 바뀌면 다시 찍고,
    // 렌더 그래프에는 장치의 mip 수로 들인다). cubemap이 null이면 0이다.
    uint32 cubemapMips = 0;
    // 지정 cube가 render target이면 그 내용의 번호다(RenderSkyLightDesc와 같다).
    uint64 cubemapContentRevision = 0;
    double sourceCubemapAngle = 0.0;
    // 실행 중 capture 값이다(Renderer 53.9절 — UE bRuntimeCapture). 켜면 아래 셋을 capture view에
    // 쓰고 render.reflection_capture.runtime_mode 0에서 계속 다시 찍는다.
    bool runtimeCapture = false;
    // capture view의 sky light 색 배율(성분 ≥ 0 — UE RuntimeSkylightScale)이다.
    Vec3 runtimeSkyLightScale{0.1f, 0.1f, 0.1f};
    // capture view의 먼 거리(cm, 0이면 끝없음 — UE MaxViewDistance)다. 넘은 물체를 고르지 않는다.
    double maxViewDistance = 0.0;
    // 투영의 먼 평면도 maxViewDistance로 두는가(걸친 물체를 화소에서 자른다 — UE
    // bFiniteFarPlane)다.
    bool finiteFarPlane = false;
};

struct RenderReflectionCaptureAdd {
    RenderReflectionCaptureId id;
    RenderReflectionCaptureDesc desc;
};

// 값 교체다(변환 포함 전체 desc). 찍은 그림이 달라지는 값이 바뀌면 다시 찍고, 밝기·영향 반경·상자
// 값만 바뀌면 셰이딩 값만 바뀐다(Renderer 53.9절).
struct RenderReflectionCaptureUpdate {
    RenderReflectionCaptureId id;
    RenderReflectionCaptureDesc desc;
};

// 값이 같은 capture를 다시 찍으라는 요청이다(Renderer 53.9절 — UE RefreshCapture).
struct RenderReflectionCaptureRefresh {
    RenderReflectionCaptureId id;
    // 프레임 예산과 상관없이 다음 준비된 프레임에 찍고 fade-in을 하지 않는다.
    bool immediate = false;
    // 옛 내용에서 새 내용으로 서서히 바꾼다.
    bool smoothBlend = false;
};

} // namespace rocks::render
