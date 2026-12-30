#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderParticles.h>

// ribbon 묶음 하나의 값이다(Docs/Design/Renderer 53.13b절 FU13b — UE
// FNiagaraRibbonCPUGeneratedVertexData·FNiagaraRibbonShapeGeometryData). 효과 시스템이 view와
// 무관한 리본 구조(순서·접선·거리·구간·단면)를 만들고, 렌더러가 view마다 나눔 수와 그리는 순서를
// 정한다. 모든 배열은 프레임 arena에 둔다.
//
// 순 번호는 sortedIndices의 번호다. 구간 하나는 순 번호 s와 s + 1을 잇는다.
//
// 사용 예:
//   render::RenderRibbonBatch& ribbon = *arena.New<render::RenderRibbonBatch>();
//   ribbon.attributes.Bind(render::RenderRibbonAttribute::Position, 0);
//   ribbon.sortedIndices = order;             // 머리 → 꼬리
//   ribbon.tangentsAndDistances = tangents;   // 같은 크기
//   ribbon.segments = segments;
//   ribbon.ribbons = ribbons;
//   ribbon.sliceVertices = slice;
//   ribbon.slicePairs = pairs;
//   batch.shape = render::RenderParticleShape::Ribbon;
//   batch.ribbon = &ribbon;
namespace rocks::render {

// ribbon 묶음의 속성이다. 번호는 셰이더 레코드(ParticleRibbonRecordLayout.h)와 같다. Previous*는
// RenderRibbonSettings::accurateMotion일 때만 읽는다.
enum class RenderRibbonAttribute : uint8 {
    Position = 0,
    Velocity = 1,
    // 리본 폭(cm)이다.
    Width = 2,
    // 접선 둘레 회전(라디안)이다.
    Twist = 3,
    Color = 4,
    Facing = 5,
    NormalizedAge = 6,
    MaterialRandom = 7,
    DynamicParameter0 = 8,
    DynamicParameter1 = 9,
    DynamicParameter2 = 10,
    DynamicParameter3 = 11,
    // 리본이 처음 생긴 곳부터의 거리(cm)다(TiledFromStart 분포).
    DistanceFromStart = 12,
    // 있으면 분포 대신 쓰는 U와, 있으면 단면 V 0–1을 옮기는 (시작, 끝)이다.
    U0Override = 13,
    V0RangeOverride = 14,
    U1Override = 15,
    V1RangeOverride = 16,
    PreviousPosition = 17,
    PreviousWidth = 18,
    PreviousTwist = 19,
    PreviousFacing = 20
};

inline constexpr uint32 RenderRibbonAttributeCount = 21;

// 속성마다 읽는 성분 수다(값 범위 검사).
ROCKS_RENDERDATA_API uint32
RenderRibbonAttributeComponents(RenderRibbonAttribute attribute) noexcept;

// 속성마다 첫 성분의 offset과 속성이 없을 때 읽는 기본값이다.
struct RenderRibbonAttributes {
    // 기본값은 UE와 같다: 폭 1 cm, 색 1, dynamic parameter 1, V 범위 (0, 1), 나머지 0.
    ROCKS_RENDERDATA_API RenderRibbonAttributes() noexcept;

    // offset번 성분부터 읽게 한다. half면 halfValues의 성분 번호다.
    void Bind(RenderRibbonAttribute attribute, uint32 offset, bool half = false) noexcept {
        offsets[static_cast<uint32>(attribute)] =
            half ? (offset | RenderParticleHalfAttribute) : offset;
    }

    void SetDefault(RenderRibbonAttribute attribute, const Vec4& value) noexcept {
        defaults[static_cast<uint32>(attribute)] = value;
    }

    uint32 offsets[RenderRibbonAttributeCount];
    Vec4 defaults[RenderRibbonAttributeCount];
};

// 리본 면이 바라보는 방향이다(UE ENiagaraRibbonFacingMode).
enum class RenderRibbonFacing : uint8 {
    // 카메라 위치를 본다.
    Screen = 0,
    // Facing 속성 방향을 본다.
    Custom = 1,
    // Facing 속성이 리본의 옆 방향이다.
    CustomSideVector = 2
};

// 투명 리본 안 구간을 그리는 순서다(UE ENiagaraRibbonDrawDirection).
enum class RenderRibbonDrawDirection : uint8 {
    FrontToBack = 0,
    BackToFront = 1
};

// 리본을 따라 U를 정하는 방식이다(UE ENiagaraRibbonUVDistributionMode). 분포 배율은 리본마다
// RenderRibbonInfo가 준다.
enum class RenderRibbonUvDistribution : uint8 {
    // 구간마다 같은 간격이다.
    ScaledUniformly = 0,
    // 거리에 비례하고 리본 전체가 0–1이다.
    ScaledUsingRibbonLength = 1,
    // 거리에 비례하고 정한 길이마다 되풀이한다.
    TiledOverRibbonLength = 2,
    // DistanceFromStart에 비례한다.
    TiledFromStartOverRibbonLength = 3
};

// UV 채널 하나의 설정이다. U의 배율·offset은 리본마다 RenderRibbonInfo에 있다.
struct RenderRibbonUv {
    RenderRibbonUvDistribution distribution = RenderRibbonUvDistribution::ScaledUniformly;
    float vScale = 1.0f;
    float vOffset = 0.0f;
};

struct RenderRibbonSettings {
    RenderRibbonFacing facing = RenderRibbonFacing::Screen;
    RenderRibbonDrawDirection drawDirection = RenderRibbonDrawDirection::FrontToBack;
    // 참이면 입자 값이 물체의 local 공간이다. 거짓이면 worldOrigin에 더한 world 위치다.
    bool localSpace = false;
    // 이전 프레임 속성으로 velocity를 낸다. 거짓이면 위치 − 속도 × deltaSeconds다.
    bool accurateMotion = false;
    // 단면 위쪽을 법선으로 쓴다. 거짓이면 facing이다(UE bUseGeometryNormals — 평면이 아닌 단면은
    // 늘 참).
    bool geometryNormals = false;
    // 카메라 반대쪽을 보는 법선을 뒤집는다(여러 평면을 양면으로 그릴 때).
    bool flipNormalToView = false;
    // 뒷면도 그린다. 거짓이면 머티리얼 설정을 따른다(UE bUseMaterialBackfaceCulling의 반대).
    bool drawBackFaces = true;
    // 머티리얼에 값을 주는 dynamic parameter의 성분 bit(번호 × 4 + 성분, 0–15)다.
    uint16 dynamicParameterMask = 0;
    // world 공간 입자 위치의 기준점(cm)이다.
    Vec3d worldOrigin{};
    // UV 채널 0·1이다.
    RenderRibbonUv uvs[2];
};

// 구간을 몇 번 나눌지 정하는 값이다. 렌더러가 view마다 계산하고 CVar 상한으로 자른다.
struct RenderRibbonTessellation {
    // 이 묶음의 상한(1 이상)이다. 1이면 나누지 않는다. automatic이면 CVar 상한만 쓴다.
    uint32 maxFactor = 16;
    // 참이면 늘 maxFactor로 나눈다(automatic이 아닐 때).
    bool constantFactor = false;
    // 참이면 화면 공간 오차도 본다. 거짓이면 절대 오차만 본다.
    bool screenSpace = true;
    // 참이면 상한·최소 각·화면 오차에 CVar 값을 쓴다(UE Automatic).
    bool automatic = true;
    // 각이 이보다 크게 꺾이면 나눈다(라디안, automatic이 아닐 때). 0이면 늘 maxFactor다.
    float minAngle = 0.0f;
    // 이미터가 평활한 평균 구간 값이다(UE FNiagaraRibbonTessellationSmoothingData): 꺾인
    // 각(라디안)과 곡률 반지름(cm), 비틀린 각과 비틀림 곡률 반지름.
    float segmentAngle = 0.0f;
    float segmentCurvature = 0.0f;
    float twistAngle = 0.0f;
    float twistCurvature = 0.0f;
    // 0 이상이면 카메라 거리 대신 쓰는 거리(cm)다.
    float distanceOverride = -1.0f;
};

// 리본 하나다.
struct RenderRibbonInfo {
    // 머리와 꼬리의 월드 위치다(그리는 방향을 고른다).
    Vec3d start{};
    Vec3d end{};
    // segments 안 구간이다.
    uint32 firstSegment = 0;
    uint32 segmentCount = 0;
    // 첫·마지막 순 번호다.
    uint32 firstIndex = 0;
    uint32 lastIndex = 0;
    // UV 채널마다 U = 분포 값 × distribution × scale + offset이다.
    float uScale[2] = {1.0f, 1.0f};
    float uOffset[2] = {0.0f, 0.0f};
    float uDistribution[2] = {1.0f, 1.0f};
};

// 단면 정점이다. 위치는 폭 1 기준(x 옆, y 위)이다.
struct RenderRibbonSliceVertex {
    Vec2 position{};
    Vec2 normal = Vec2(0.0f, 1.0f);
    float textureV = 0.0f;
};

// 이웃 단면을 잇는 사각형 하나의 단면 정점 둘이다.
struct RenderRibbonSlicePair {
    uint16 first = 0;
    uint16 second = 0;
};

// 사각형 수의 상한이다.
inline constexpr uint32 MaxRenderRibbonSlicePairs = 512;

struct RenderRibbonBatch {
    RenderRibbonAttributes attributes;
    RenderRibbonSettings settings;
    RenderRibbonTessellation tessellation;
    // 순 번호 → 입자 번호다. 리본마다 머리에서 꼬리 순이다.
    Span<const uint32> sortedIndices;
    // 순 번호마다 (접선 xyz, 리본 시작부터의 거리)다.
    Span<const Vec4> tangentsAndDistances;
    // 순 번호마다 리본 번호다. 리본이 하나면 비워도 된다.
    Span<const uint32> ribbonIndices;
    // 구간의 시작 순 번호다. 리본마다 이어져 있다.
    Span<const uint32> segments;
    Span<const RenderRibbonInfo> ribbons;
    Span<const RenderRibbonSliceVertex> sliceVertices;
    Span<const RenderRibbonSlicePair> slicePairs;
};

} // namespace rocks::render
