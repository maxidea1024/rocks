#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <IgnisCore/Scene/BakeTransform.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 라이트맵을 받지 않는 인스턴스의 allocation 값이다.
inline constexpr uint32 BakeNoAllocation = NumericLimits<uint32>::Max();

// 자기 표면을 쓰는 인스턴스의 surfaceInstance 값이다.
inline constexpr uint32 BakeOwnSurface = NumericLimits<uint32>::Max();

// 인스턴스 플래그 bit다(Docs/Design/Ignis 14.8.3절 — UE GPU Lightmass와 같은 조합, Scene.cpp:727,
// 943).
enum class BakeInstanceFlags : uint32 {
    None = 0,
    // castShadow && castStaticShadow.
    CastShadow = 1u << 0,
    CastShadowAsTwoSided = 1u << 1,
    ShadowIndirectOnly = 1u << 2,
    UseTwoSidedLighting = 1u << 3,
    UseEmissiveForStaticLighting = 1u << 4,
    // 변환 행렬식이 음수다(감김을 뒤집어 앞·뒷면을 맞춘다 — 4.4절).
    NegativeDeterminant = 1u << 5,
    ForceVolumetric = 1u << 6,
    // 가림에만 쓴다(굽기 대상 Level 밖이거나 IG3e 대상 — 라이트맵을 받지 않는다).
    OccluderOnly = 1u << 7,
    // 하늘 capture의 첫 광선에 보인다(14.12.5절). 추출이 하늘을 찍는 동안만 있고, 굽기 장면에
    // 있으면 형식 위반이다.
    SkyCapture = 1u << 8,
};

// 정해진 플래그 bit 전부다(나머지 bit가 서 있으면 형식 위반이다).
inline constexpr uint32 BakeInstanceKnownFlags = (1u << 8) - 1u;

constexpr uint32 BakeInstanceFlagBit(BakeInstanceFlags flag) noexcept {
    return static_cast<uint32>(flag);
}

// 굽기 장면의 기하 인스턴스다(Docs/Design/Ignis 14.8.3절). 정렬 키는 (key, subIndex, lod)다. LOD
// 거르기(8.1.1절)는 (key, subIndex)가 같은 인스턴스를 한 컴포넌트로 본다.
//
// 예:
//   BakeInstance instance;
//   instance.key = componentKey;
//   instance.flags = BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
struct BakeInstance {
    LightBakeKey key;
    // ISM 인스턴스 번호다(그 밖은 0).
    uint32 subIndex = 0;
    // BakeScene::meshes 번호다.
    uint32 mesh = 0;
    // 쿠킹 LOD 번호다.
    uint32 lod = 0;
    // BakeScene::instanceMaterials 안 이 인스턴스 몫의 시작이다. 메시 section마다 머티리얼 조합
    // 번호 하나(section 순서)이고, 인스턴스 순서대로 빈틈없이 잇는다.
    uint32 firstMaterial = 0;
    // 장면 원점 기준 지역 → world 변환이다.
    BakeTransform localToWorld;
    // BakeInstanceFlags bit 합이다.
    uint32 flags = 0;
    float diffuseBoost = 1.0f;
    float emissiveBoost = 1.0f;
    // BakeScene::allocations 번호이거나 BakeNoAllocation이다.
    uint32 allocation = BakeNoAllocation;
    // 이 인스턴스가 만든 볼륨 라이트맵 벽돌을 저장할 Level의 번호다. 0이 주 Level이고, 되돌릴 표는
    // 추출 결과가 갖는다. 대개 인스턴스를 가진 Level이고, 저장할 에셋이 없는 Level이면 0이다.
    uint32 level = 0;
    // 이 LOD가 받을 수 있는 라이트맵의 한 변(texel)이다. 받을 수 없으면 0이다. 굽기 집합 밖이라
    // 할당이 없는 인스턴스에도 있다. 볼륨 라이트맵의 벽돌이 굽기 집합에 따라 달라지지 않게 한다.
    uint32 lightmapResolution = 0;
    // 인스턴스 공간 표면(BakeScene::instanceSurfaces)을 빌려 오는 인스턴스의 번호이거나
    // BakeOwnSurface다. 저장한 자료로 만드는 인스턴스는 같은 메시와 조합을 쓰는 첫 인스턴스의
    // 표면을 함께 쓴다(Docs/Design/Ignis 14.8.11절). 빌려 준 쪽은 다시 빌리지 않는다.
    uint32 surfaceInstance = BakeOwnSurface;

    friend constexpr bool operator==(const BakeInstance&, const BakeInstance&) noexcept = default;
};

} // namespace rocks
