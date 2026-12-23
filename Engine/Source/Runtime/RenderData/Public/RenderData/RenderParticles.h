#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMaterialDesc.h>

// 입자 그리기의 프레임 값이다(Docs/Design/Renderer 53.13절 FU13). 효과 시스템(Plume)이 프레임
// arena에 입자 값(SoA)과 묶음 목록을 두고 RendererFramePacket::particles로 넘긴다. 렌더러는 값
// 버퍼를 한 번 올리고 정점 입력 셰이더(PlumeSprite·PlumeRibbon·PlumeMesh)가 정점을 펼친다.
//
// 물체는 RenderInstanceKind::Particles 장면 행이다(위치·bounds·플래그). 묶음 하나는 효과 렌더러
// 하나이고 자기 물체를 가리킨다. 묶음이 없는 프레임에는 그 물체를 그리지 않는다.
//
// 성분 c의 입자 i 값은 values[firstValue + (offset + c) * floatStride + i]다. offset의 최상위 bit
// (RenderParticleHalfAttribute)이 켜져 있으면 halfValues에서 같은 식으로 읽는다.
//
// 사용 예:
//   render::RenderParticleBatch batch;
//   batch.object = instance;
//   batch.material = material;
//   batch.count = particleCount;
//   batch.floatStride = particleCapacity;
//   batch.attributes.Bind(render::RenderSpriteAttribute::Position, 0); // values의 0–2번 성분
//   packet.particles.values = values;
//   packet.particles.batches = Span<const render::RenderParticleBatch>(&batch, 1);
namespace rocks::render {

struct RenderMeshParticleBatch;
struct RenderRibbonBatch;

// 속성이 없다는 offset이다(기본값을 읽는다). half bit보다 먼저 본다.
inline constexpr uint32 RenderParticleNoAttribute = 0xFFFF'FFFFu;
// halfValues의 성분 번호라는 표시다(UE NiagaraParticleAccess.ush의 최상위 bit).
inline constexpr uint32 RenderParticleHalfAttribute = 1u << 31;

// 입자 모양이다.
enum class RenderParticleShape : uint8 {
    Sprite = 0,
    // 입자를 잇는 띠다(RenderRibbonBatch.h, 53.13b절 FU13b).
    Ribbon = 1,
    // 입자마다 정적 메시 하나다(RenderMeshParticleBatch.h, 53.13c절 FU13c).
    Mesh = 2
};

inline constexpr uint32 ParticleShapeCount = 3;

// sprite 묶음의 속성이다. 번호는 셰이더 레코드(ParticleSpriteRecordLayout.h)와 같다. Previous*는
// 이전 프레임 값이다(RenderSpriteSettings::accurateMotion일 때만 읽는다).
enum class RenderSpriteAttribute : uint8 {
    Position = 0,
    Velocity = 1,
    // 화면 안 회전(도)이다.
    Rotation = 2,
    // 가로·세로 크기(cm)다. 음수면 그 축의 UV를 뒤집는다.
    Size = 3,
    Color = 4,
    Facing = 5,
    Alignment = 6,
    // SubUV 프레임 번호(실수)다.
    SubImage = 7,
    // 카메라 쪽으로 당기는 거리(cm)다.
    CameraOffset = 8,
    UvScale = 9,
    Pivot = 10,
    NormalizedAge = 11,
    MaterialRandom = 12,
    DynamicParameter0 = 13,
    DynamicParameter1 = 14,
    DynamicParameter2 = 15,
    DynamicParameter3 = 16,
    PreviousPosition = 17,
    PreviousVelocity = 18,
    PreviousRotation = 19,
    PreviousSize = 20,
    PreviousFacing = 21,
    PreviousAlignment = 22,
    PreviousCameraOffset = 23,
    PreviousPivot = 24
};

inline constexpr uint32 RenderSpriteAttributeCount = 25;

// 속성마다 읽는 성분 수다(값 범위 검사).
ROCKS_RENDERDATA_API uint32
RenderSpriteAttributeComponents(RenderSpriteAttribute attribute) noexcept;

// 속성마다 첫 성분의 offset과 속성이 없을 때 읽는 기본값이다.
struct RenderSpriteAttributes {
    // 기본값은 UE와 같다: 크기 50 cm, 색 1, facing·alignment (1, 0, 0), UV 배율 1, pivot 가운데,
    // dynamic parameter 1, 나머지 0.
    ROCKS_RENDERDATA_API RenderSpriteAttributes() noexcept;

    // offset번 성분부터 읽게 한다. half면 halfValues의 성분 번호다.
    void Bind(RenderSpriteAttribute attribute, uint32 offset, bool half = false) noexcept {
        offsets[static_cast<uint32>(attribute)] =
            half ? (offset | RenderParticleHalfAttribute) : offset;
    }

    void SetDefault(RenderSpriteAttribute attribute, const Vec4& value) noexcept {
        defaults[static_cast<uint32>(attribute)] = value;
    }

    uint32 offsets[RenderSpriteAttributeCount];
    Vec4 defaults[RenderSpriteAttributeCount];
};

// sprite의 up 축을 정하는 방식이다(UE ENiagaraSpriteAlignment — Automatic은 호출자가 푼다).
enum class RenderSpriteAlignment : uint8 {
    // 화면 위쪽이다.
    Unaligned = 0,
    // 속도 방향이다. 회전은 쓰지 않는다.
    VelocityAligned = 1,
    // Alignment 속성 방향이다.
    CustomAlignment = 2
};

// sprite가 바라보는 방향이다(UE ENiagaraSpriteFacingMode — Automatic은 호출자가 푼다).
enum class RenderSpriteFacing : uint8 {
    // 카메라 방향 축에 맞추고 up은 카메라 up이다.
    FaceCamera = 0,
    // 카메라 평면과 나란하다.
    FaceCameraPlane = 1,
    // Facing 속성 방향이다.
    CustomFacingVector = 2,
    // 카메라 위치를 본다.
    FaceCameraPosition = 3,
    // 가까우면 카메라 위치, 멀면 카메라 평면으로 섞는다(minFacingBlendDistance–max).
    FaceCameraDistanceBlend = 4
};

// 픽셀 기저 법선이다(UE 정점 법선 방식 NormalsType).
enum class RenderSpriteNormals : uint8 {
    CameraFacing = 0,
    Spherical = 1,
    Cylindrical = 2
};

// sprite 묶음의 모양 설정이다.
struct RenderSpriteSettings {
    RenderSpriteAlignment alignment = RenderSpriteAlignment::Unaligned;
    RenderSpriteFacing facing = RenderSpriteFacing::FaceCamera;
    RenderSpriteNormals normals = RenderSpriteNormals::CameraFacing;
    // 참이면 입자 값이 물체의 local 공간이다. 거짓이면 worldOrigin에 더한 world 위치다.
    bool localSpace = false;
    // 이전 프레임 속성으로 velocity를 낸다. 거짓이면 위치 − 속도 × deltaSeconds다.
    bool accurateMotion = false;
    // SubUV 프레임 둘을 섞는다.
    bool subImageBlend = false;
    // 1픽셀보다 작은 sprite를 1픽셀로 키우고 색을 줄인다(직교 view에서는 끈다).
    bool pixelCoverage = false;
    // 카메라 축에서 HMD roll을 뺀다.
    bool removeHmdRoll = false;
    // 머티리얼에 값을 주는 dynamic parameter의 성분 bit(번호 × 4 + 성분, 0–15)다. 꺼진 성분은
    // 머티리얼 기본값을 쓴다(UE MaterialParamValidMask).
    uint16 dynamicParameterMask = 0;
    // world 공간 입자 위치의 기준점(cm)이다.
    Vec3d worldOrigin{};
    // SubUV 가로·세로 수(1 이상)다.
    Vec2 subImageSize = Vec2(1.0f, 1.0f);
    // FaceCameraDistanceBlend가 섞는 거리(cm)다.
    float minFacingBlendDistance = 0.0f;
    float maxFacingBlendDistance = 0.0f;
    // 픽셀 coverage가 색에 곱하는 비율이다(RGBA마다 0이면 그대로, 1이면 전부).
    Vec4 pixelCoverageColorBlend = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    // macro UV 반지름(cm, 0이면 macro UV가 (0, 0, 1, 1))이다.
    float macroUvRadius = 0.0f;
    // 구·원통 법선의 중심(world cm)과 원통 축(단위 벡터)이다.
    Vec3d normalsCenter{};
    Vec3 normalsAxis = Vec3(0.0f, 0.0f, 1.0f);
    // cutout 정점(sprite 평면 UV, 모든 SubUV 프레임 순)이다. 정점 수는 0(사각형)·4·8이고 배열
    // 크기는 정점 수 × 프레임 수다.
    uint32 cutoutVertexCount = 0;
    Span<const Vec2> cutoutVertices;
};

// 입자 정렬 방식이다(UE ENiagaraSortMode).
enum class RenderParticleSortMode : uint8 {
    None = 0,
    // 카메라 앞 방향 깊이의 내림차순이다.
    ViewDepth = 1,
    // 카메라까지 거리의 내림차순이다.
    ViewDistance = 2,
    // customAttribute 값의 오름차순·내림차순이다.
    CustomAscending = 3,
    CustomDescending = 4
};

// 묶음 안 입자 정렬이다. 렌더러가 view마다 한다. 속성(깊이·거리는 Position, custom은
// customAttribute)이 없으면 정렬하지 않는다.
struct RenderParticleSort {
    RenderParticleSortMode mode = RenderParticleSortMode::None;
    // 거짓이면 불투명 머티리얼도 정렬한다.
    bool onlyWhenTranslucent = true;
    uint32 customAttribute = RenderParticleNoAttribute;
};

// 묶음 안 입자 컬링이다. 조건을 통과한 입자만 그린다.
struct RenderParticleCull {
    // intValues의 성분 번호다. 그 int32 값이 visibilityTag와 같은 입자만 남긴다(없으면 끈다).
    uint32 visibilityTagAttribute = RenderParticleNoAttribute;
    int32 visibilityTag = 0;
    // 참이면 카메라까지 거리(cm)가 [minDistance, maxDistance]인 입자만 남긴다.
    bool distanceCulling = false;
    float minDistance = 0.0f;
    float maxDistance = 0.0f;
};

// 묶음 하나의 머티리얼 매개변수 덮어쓰기다. 머티리얼 행을 바꾸지 않고 그 묶음의 상수·텍스처만
// 바꾼다(동적 머티리얼 인스턴스와 결과가 같다).
struct RenderParticleMaterialOverride {
    // RenderMaterialDesc 매개변수 순 번호다. static 매개변수는 셰이더가 달라 받지 않는다.
    uint32 parameter = 0;
    // Scalar와 DynamicBool은 x, Vector는 넷이다.
    Vec4 value{};
    // Texture 매개변수일 때만 쓴다. 텍스처 종류(2D·Cube …)는 매개변수 기본 텍스처와 같아야 한다.
    RenderTextureRef texture;
    // texture의 쿠킹 mip 0 크기다(머티리얼의 텍스처 크기 노드가 읽는다).
    RenderTextureExtent textureExtent;

    bool operator==(const RenderParticleMaterialOverride&) const noexcept = default;
};

struct RenderParticleBatch {
    // RenderInstanceKind::Particles 장면 행이다(같은 packet에서 더해도 된다).
    RenderInstanceId object;
    // Mesh 모양은 섹션마다 머티리얼이 있어 비운다(덮어쓰기 구간도 같다).
    RenderMaterialId material;
    RenderParticleShape shape = RenderParticleShape::Sprite;
    // 값 배열 안 시작과 성분 사이 간격(원소 수)이다. 종류마다 따로다.
    uint32 firstValue = 0;
    uint32 floatStride = 0;
    uint32 firstHalf = 0;
    uint32 halfStride = 0;
    uint32 firstInt = 0;
    uint32 intStride = 0;
    // 입자 수다. 0이면 그리지 않는다.
    uint32 count = 0;
    // 효과의 시뮬레이션 tick 간격(초)이다(프레임 간격이 아니다).
    float deltaSeconds = 0.0f;
    // 같은 물체 안 투명 묶음의 순서다(작은 값이 먼저).
    int32 sortOrderHint = 0;
    // 그림자를 드리운다(물체의 RenderInstanceCastShadow도 켜져야 한다).
    bool castShadow = true;
    // 거짓이면 편집 hit proxy에 그리지 않는다.
    bool hitProxy = true;
    // 거짓이면 입자의 velocity를 쓰지 않는다(그 픽셀은 카메라 움직임만 — UE motion vector 끔).
    bool velocity = true;
    // sprite와 mesh만 쓴다(ribbon은 기본값이어야 한다).
    RenderParticleSort sort;
    RenderParticleCull cull;
    // RenderParticleFrame::materialOverrides 안 구간이다.
    uint32 firstOverride = 0;
    uint32 overrideCount = 0;
    // Sprite 모양의 값이다.
    RenderSpriteAttributes attributes;
    RenderSpriteSettings sprite;
    // Ribbon 모양의 값이다(프레임 arena). Ribbon이면 null일 수 없다.
    const RenderRibbonBatch* ribbon = nullptr;
    // Mesh 모양의 값이다(프레임 arena). Mesh면 null일 수 없다.
    const RenderMeshParticleBatch* mesh = nullptr;
};

struct RenderParticleFrame {
    Span<const float> values;
    // IEEE binary16 bit다.
    Span<const uint16> halfValues;
    // CPU 컬링만 읽는다.
    Span<const int32> intValues;
    Span<const RenderParticleMaterialOverride> materialOverrides;
    Span<const RenderParticleBatch> batches;
};

} // namespace rocks::render
