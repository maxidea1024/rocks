#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderParticles.h>

// mesh 입자 묶음 하나의 값이다(Docs/Design/Renderer 53.13c절 FU13c — UE FNiagaraRendererMeshes).
// 입자 하나가 정적 메시 하나를 그린다. 묶음 하나는 메시 하나이고, 메시를 여럿 쓰는 효과는 같은 값
// 배열을 가리키는 묶음을 여럿 넘긴다(meshIndex로 입자를 나눈다). LOD는 렌더러가 view마다 고른다.
// 모든 배열은 프레임 arena에 둔다.
//
// 머티리얼은 섹션마다 있으므로 RenderParticleBatch::material과 overrideCount는 비워 둔다.
//
// 사용 예:
//   render::RenderMeshParticleBatch& mesh = *arena.New<render::RenderMeshParticleBatch>();
//   mesh.attributes.Bind(render::RenderMeshParticleAttribute::Position, 0);
//   mesh.attributes.Bind(render::RenderMeshParticleAttribute::Scale, 3);
//   mesh.lods = lods;        // 0번이 가장 자세하다
//   batch.shape = render::RenderParticleShape::Mesh;
//   batch.mesh = &mesh;
namespace rocks::render {

// mesh 묶음의 속성이다. 번호는 셰이더 레코드(ParticleMeshRecordLayout.h)와 같다. Previous*는
// RenderMeshParticleSettings::accurateMotion일 때만 읽는다.
enum class RenderMeshParticleAttribute : uint8 {
    Position = 0,
    Velocity = 1,
    // quaternion(x, y, z, w)이다. 정규화하지 않아도 된다.
    Rotation = 2,
    Scale = 3,
    // 머티리얼의 입자 색이다. 정점 색은 메시의 것이다.
    Color = 4,
    // SubUV 프레임 번호(실수)다.
    SubImage = 5,
    // 카메라 쪽으로 당기는 거리(cm)다.
    CameraOffset = 6,
    NormalizedAge = 7,
    MaterialRandom = 8,
    DynamicParameter0 = 9,
    DynamicParameter1 = 10,
    DynamicParameter2 = 11,
    DynamicParameter3 = 12,
    PreviousPosition = 13,
    PreviousVelocity = 14,
    PreviousRotation = 15,
    PreviousScale = 16,
    PreviousCameraOffset = 17
};

inline constexpr uint32 RenderMeshParticleAttributeCount = 18;

// 속성마다 읽는 성분 수다(값 범위 검사).
ROCKS_RENDERDATA_API uint32
RenderMeshParticleAttributeComponents(RenderMeshParticleAttribute attribute) noexcept;

// 속성마다 첫 성분의 offset과 속성이 없을 때 읽는 기본값이다.
struct RenderMeshParticleAttributes {
    // 기본값은 UE와 같다: 배율 1, 회전 항등, 색 1, dynamic parameter 1, 나머지 0.
    ROCKS_RENDERDATA_API RenderMeshParticleAttributes() noexcept;

    // offset번 성분부터 읽게 한다. half면 halfValues의 성분 번호다.
    void Bind(RenderMeshParticleAttribute attribute, uint32 offset, bool half = false) noexcept {
        offsets[static_cast<uint32>(attribute)] =
            half ? (offset | RenderParticleHalfAttribute) : offset;
    }

    void SetDefault(RenderMeshParticleAttribute attribute, const Vec4& value) noexcept {
        defaults[static_cast<uint32>(attribute)] = value;
    }

    uint32 offsets[RenderMeshParticleAttributeCount];
    Vec4 defaults[RenderMeshParticleAttributeCount];
};

// 메시 X축이 향하는 방향이다(UE ENiagaraMeshFacingMode).
enum class RenderMeshParticleFacing : uint8 {
    // 돌리지 않는다. 입자 회전만 쓴다.
    Default = 0,
    // 속도 방향이다. 멈춘 입자는 월드 +Z다.
    Velocity = 1,
    // 카메라 위치를 본다.
    CameraPosition = 2,
    // 카메라 평면과 나란하다.
    CameraPlane = 3
};

// 고정 축의 공간이다(UE ENiagaraMeshLockedAxisSpace). Simulation은 localSpace면 Local, 아니면
// World다.
enum class RenderMeshParticleAxisSpace : uint8 {
    Simulation = 0,
    World = 1,
    Local = 2
};

// 메시 offset의 공간이다(UE ENiagaraMeshPivotOffsetSpace). Mesh면 입자 배율과 회전을 함께 받는다.
enum class RenderMeshParticleOffsetSpace : uint8 {
    Mesh = 0,
    Simulation = 1,
    World = 2,
    Local = 3
};

struct RenderMeshParticleSettings {
    RenderMeshParticleFacing facing = RenderMeshParticleFacing::Default;
    // 참이면 메시 Z축을 lockedAxis에 맞추고 X축을 facing에 가깝게 한다(facing이 Default면 쓰지
    // 않는다).
    bool lockAxis = false;
    RenderMeshParticleAxisSpace lockedAxisSpace = RenderMeshParticleAxisSpace::Simulation;
    // 정규화하지 않아도 된다. 길이가 0이면 안 된다.
    Vec3 lockedAxis = Vec3(0.0f, 0.0f, 1.0f);
    // 참이면 입자 값이 물체의 local 공간이다. 거짓이면 worldOrigin에 더한 world 위치다.
    bool localSpace = false;
    // 이전 프레임 속성으로 velocity를 낸다. 거짓이면 위치 − 속도 × deltaSeconds다.
    bool accurateMotion = false;
    // SubUV 프레임 둘을 섞는다.
    bool subImageBlend = false;
    // 머티리얼에 값을 주는 dynamic parameter의 성분 bit(번호 × 4 + 성분, 0–15)다.
    uint16 dynamicParameterMask = 0;
    // world 공간 입자 위치의 기준점(cm)이다.
    Vec3d worldOrigin{};
    // SubUV 가로·세로 수(1 이상)다.
    Vec2 subImageSize = Vec2(1.0f, 1.0f);
    // 모든 입자의 메시에 먼저 거는 배율·회전과 옮김(cm)이다.
    Vec3 meshScale = Vec3(1.0f, 1.0f, 1.0f);
    Quat meshRotation;
    Vec3 meshOffset{};
    RenderMeshParticleOffsetSpace meshOffsetSpace = RenderMeshParticleOffsetSpace::Mesh;
    // LOD와 거리 컬링이 쓰는 메시 bounds의 배율이다(UE MeshBoundsScale).
    Vec3 boundsScale = Vec3(1.0f, 1.0f, 1.0f);
};

// LOD를 고르는 방식이다(UE ENiagaraMeshLODMode).
enum class RenderMeshParticleLodMode : uint8 {
    // 넘긴 LOD 하나만 그린다. 고르는 것은 호출자 몫이다(UE LODLevel·LODBias).
    Fixed = 0,
    // 물체 bounds의 화면 크기로 묶음이 LOD 하나를 쓴다(UE ByComponentBounds).
    ObjectBounds = 1,
    // 물체 원점에 메시 하나를 둔 화면 크기로 묶음이 LOD 하나를 쓴다(UE ComponentOrigin).
    ObjectOrigin = 2,
    // 입자마다 고른다.
    PerParticle = 3
};

// 메시 LOD의 섹션 하나다.
struct RenderMeshParticleSection {
    // RenderMeshDesc::sections의 번호다.
    uint32 section = 0;
    RenderMaterialId material;
    // RenderParticleFrame::materialOverrides 안 구간이다.
    uint32 firstOverride = 0;
    uint32 overrideCount = 0;
    // 그림자를 드리운다(RenderParticleBatch::castShadow도 켜져야 한다).
    bool castShadow = true;
};

// 메시 LOD 하나다.
struct RenderMeshParticleLod {
    // 정적 메시여야 한다. 묶음을 넘기는 동안 살아 있어야 한다.
    RenderMeshId mesh;
    // 이 LOD로 바뀌는 화면 크기(지름 ÷ 화면 — UE ScreenSize)다. 뒤 LOD가 앞보다 크면 안 된다.
    float screenSize = 1.0f;
    Span<const RenderMeshParticleSection> sections;
};

inline constexpr uint32 MaxRenderMeshParticleLods = 8;

struct RenderMeshParticleBatch {
    RenderMeshParticleAttributes attributes;
    RenderMeshParticleSettings settings;
    // 1–MaxRenderMeshParticleLods개다. 0번이 가장 자세하다.
    Span<const RenderMeshParticleLod> lods;
    RenderMeshParticleLodMode lodMode = RenderMeshParticleLodMode::Fixed;
    // LOD 화면 크기에 곱하는 배율(0보다 크다)이다. 크면 더 일찍 간단한 LOD로 바뀐다.
    float lodDistanceFactor = 1.0f;
    // intValues의 성분 번호다. 그 int32 값이 meshIndex와 같은 입자만 그린다(없으면 모두).
    uint32 meshIndexAttribute = RenderParticleNoAttribute;
    int32 meshIndex = 0;
};

} // namespace rocks::render
