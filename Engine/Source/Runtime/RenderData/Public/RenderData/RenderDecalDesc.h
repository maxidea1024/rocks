#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderIds.h>

// 장면 decal 기술이다(Docs/Design/Renderer 30.5절 RS7d — UE FDeferredDecalSceneProxyDesc·
// FDeferredDecalProxy의 렌더 몫). 게임 lane이 DecalComponent(CM8)에서 읽어 보낸다. 렌더러는
// view마다 보이는 decal을 골라 정렬하고 decal 머티리얼로 장면 깊이 위에 투영한다.
namespace rocks::render {

// decal 화면 크기 fade 기본값이다(UE UDecalComponent::FadeScreenSize 기본 0.01 — 0이면 끈다).
inline constexpr double DefaultDecalFadeScreenSize = 0.01;

struct RenderDecalDesc {
    // decal 상자(local [−1, 1]³)의 local → world 행렬(world cm, 행 벡터 p · M)이다. UE
    // GetTransformIncludingDecalSize(컴포넌트 변환 × DecalSize — 상자 축 X가 투영 방향)와 같다.
    // 계산은 컴포넌트 쪽이다.
    Mat4d decalToWorld = Mat4d::Identity();
    // decal 머티리얼(DeferredDecal 영역 — 아니면 그리지 않고 Error 한 번)이다. null이면 그리지
    // 않는다.
    RenderMaterialId material;
    // 정렬 순서(작을수록 먼저 그려 아래에 깔린다 — UE SortOrder)다.
    int32 sortOrder = 0;
    // 화면 크기 fade 문턱(UE FadeScreenSize — 원근 view에서 화면 크기가 이 값 근처로 작아지면
    // 흐려지고 사라진다, 0이면 끈다, 음수면 늘 보이지 않는다)이다.
    double fadeScreenSize = DefaultDecalFadeScreenSize;
    // 수명 fade(UE bShouldFade·InitializeFadingParameters)다. fading이 참일 때만 쓴다: 시작 시각
    // 둘은 사라지기·나타나기를 세기 시작한 world 시간(초 — ViewDesc::time과 같은 시계), 나머지는
    // 초다(지속 시간 0이면 그 방향 fade가 없다). 지연은 음수여도 된다(이미 그만큼 지난 상태다 —
    // UE와 같다).
    bool fading = false;
    double fadeOutSpawnTime = 0.0;
    double fadeInSpawnTime = 0.0;
    double fadeStartDelay = 0.0;
    double fadeDuration = 0.0;
    double fadeInStartDelay = 0.0;
    double fadeInDuration = 0.0;
    // decal 색 매개변수(UE DecalColor — 머티리얼 DecalColor 노드가 읽는다, 선형)다.
    Vec4 decalColor{1.0f, 1.0f, 1.0f, 1.0f};
    // 그리는가다(거짓이면 장면에 남고 그리지 않는다 — UE 숨김).
    bool visible = true;
};

struct RenderDecalAdd {
    RenderDecalId id;
    RenderDecalDesc desc;
};

// 값 교체다(변환 포함 전체 desc).
struct RenderDecalUpdate {
    RenderDecalId id;
    RenderDecalDesc desc;
};

} // namespace rocks::render
