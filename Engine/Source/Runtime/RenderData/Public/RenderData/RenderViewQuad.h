#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Curves/CurveTypes.h>

// 카메라를 보는 사각형과 그 정점 식이다(Docs/Design/EngineRuntime 48.3절, Renderer 60장 — UE
// MaterialBillboardComponent.cpp:114–245). view마다 정점이 다르므로 렌더러가 view를 정할 때 만든다.
namespace rocks::render {

// 거리(cm) → 배율 커브다. present가 거짓이면 배율 1이다. 키가 없으면 defaultValue, 그것도 없으면
// 0이다.
//
// 수명: keys는 부른 쪽의 것이다. 이 값을 쓰는 동안 살아 있어야 한다.
struct RenderViewQuadCurve {
    Span<const TangentCurveKey> keys;
    Optional<float> defaultValue;
    CurveExtrapolation preExtrapolation = CurveExtrapolation::Constant;
    CurveExtrapolation postExtrapolation = CurveExtrapolation::Constant;
    bool present = false;
};

// 사각형 하나다. 크기는 반 크기(cm)이고, sizeIsInScreenSpace면 화면 기준이다.
struct RenderViewQuad {
    float halfHeight = 0.0f;
    float halfWidth = 0.0f;
    bool sizeIsInScreenSpace = false;
    RenderViewQuadCurve sizeCurve;
    RenderViewQuadCurve opacityCurve;
};

// 정점을 만들 view다. 세 축은 월드의 단위 벡터이고 서로 수직이다.
struct RenderViewQuadView {
    Vec3d cameraLocation;
    Vec3d right = Vec3d(0.0, 1.0, 0.0);
    Vec3d up = Vec3d(0.0, 0.0, 1.0);
    Vec3d forward = Vec3d(1.0, 0.0, 0.0);
    // jitter가 없는 투영 행렬의 M00 ÷ M11이다.
    double widthScale = 1.0;
    bool orthographic = false;
};

// 정점 하나다(물체의 로컬 공간). 쌍법선은 cross(법선, 접선) × bitangentSign이고, 셰이더가
// localToWorld 행렬식의 부호를 다시 곱한다.
struct RenderViewQuadVertex {
    Vec3 position;
    Vec3 tangent;
    Vec3 normal;
    float bitangentSign = 1.0f;
    Vec2 texCoord;
    // 정점 색의 알파다([0, 1]). RGB는 흰색이다.
    float opacity = 1.0f;
};

inline constexpr uint32 RenderViewQuadVertexCount = 4;
inline constexpr uint32 RenderViewQuadIndexCount = 6;

// 정점을 잇는 순서다. 앞면이 카메라를 본다. mirrored는 localToWorld의 행렬식이 음수라는 뜻이다:
// 셰이더가 양면 머티리얼의 앞뒤에 그 부호를 곱하므로 순서를 뒤집어 상쇄한다.
ROCKS_RENDERDATA_API Span<const uint16> RenderViewQuadIndices(bool mirrored) noexcept;

// quad의 정점을 view에서 만든다. 정점은 왼쪽 위, 왼쪽 아래, 오른쪽 위, 오른쪽 아래 순서다. 물체의
// 회전과 scale은 그림에 나타나지 않는다. 할당하지 않고, 같은 입력이면 같은 값이다.
//
// 만들 수 없으면 거짓이고 vertices의 값은 정해지지 않는다: localToWorld를 뒤집을 수 없음(scale 0),
// 결과가 유한하지 않음.
//
// 사용 예:
//   RenderViewQuadVertex vertices[RenderViewQuadVertexCount];
//   if (BuildRenderViewQuad(quad, view, localToWorld, vertices)) { /* 버퍼에 더한다 */ }
ROCKS_RENDERDATA_API bool
BuildRenderViewQuad(const RenderViewQuad& quad, const RenderViewQuadView& view,
                    const Mat4d& localToWorld,
                    RenderViewQuadVertex (&vertices)[RenderViewQuadVertexCount]) noexcept;

} // namespace rocks::render
