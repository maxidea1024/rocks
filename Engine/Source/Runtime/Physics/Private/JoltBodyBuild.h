#pragma once

#include "JoltConversions.h"
#include "JoltSharedShapes.h"

#include <Base/NumericLimits.h>
#include <Collision/BodySettings.h>
#include <Collision/CollisionProfileTable.h>
#include <Collision/CollisionShape.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Physics/PhysicsSettings.h>
#include <World/Physics/BodyGeometry.h>
#include <Collision/BodyMaterial.h>
#include <World/Physics/BodyMotion.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/BodyWeldDesc.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/TriangleMaterialMask.h>

// Jolt.h가 Jolt의 모든 헤더보다 먼저 와야 한다(Core.h의 설정).
// clang-format off
#include <Physics/PhysicsShapeCook.h>
#include <Jolt/Jolt.h>
#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Body/MotionType.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <Jolt/Physics/Body/AllowedDOFs.h>
#include <Jolt/Physics/Body/MassProperties.h>
// clang-format on

namespace rocks::physics {

// UE 캡슐 반높이·반경 하한과 원통 길이 하한(cm — BodySetup.cpp:2167-2182의 0.1)이다.
inline constexpr double MinCapsuleDimension = 0.1;
inline constexpr double MinCapsuleCylinderLength = 0.1;

// UE 질량 하한(kg — 1 g, BodyUtils.cpp:67·71)과 관성 배율을 적용하는 차이(성분, :88)다.
inline constexpr double MinBodyMassKilograms = 0.001;
inline constexpr double InertiaScaleTolerance = 1.0e-3;
// 질량에 넣는 원소가 없을 때 UE가 쓰는 대체값이다(지름 50 cm 구·1 g/cm³ —
// MassProperties.cpp:474-483): 질량 kg, 관성 대각 kg·cm².
inline constexpr double FallbackBodyMassKilograms = 523.0;
inline constexpr double FallbackBodyInertiaKilogramSquareCentimeters = 5.24e5;
// UE 관성 주축 판정의 "거의 대각" 문턱이다(비대각² 합 / (대각합/3)² — UE_SMALL_NUMBER,
// MassProperties.cpp:24-38).
inline constexpr double InertiaDiagonalTolerance = 1.0e-8;

// 원소 잎 형상 user data 배치다(7.1.21·7.1.22·7.1.29절): 마커 bit | 양면(bit 59) | 삼각형
// 메시(bit 58) | 질의 역할(bit 56 단순, bit 57 complex) | 부분 번호(bit 40–55) | 원소 충돌 켬(bit
// 32–39) | 원소 번호(bit 0–31).
// compound·감싸기 형상은 0이다(마커 없음 — 필터 통과).
inline constexpr JPH::uint64 ElementUserDataTag = JPH::uint64(1) << 63;
inline constexpr uint32 ElementEnabledShift = 32;
inline constexpr JPH::uint64 ElementEnabledMask = 0xff;
inline constexpr uint32 ElementPartShift = 40;
inline constexpr JPH::uint64 ElementPartMask = NumericLimits<uint16>::Max();
inline constexpr JPH::uint64 ElementIndexMask = NumericLimits<uint32>::Max();
inline constexpr JPH::uint64 ElementSimpleQueryBit = JPH::uint64(1) << 56;
inline constexpr JPH::uint64 ElementComplexQueryBit = JPH::uint64(1) << 57;
inline constexpr JPH::uint64 ElementTriangleMeshBit = JPH::uint64(1) << 58;
inline constexpr JPH::uint64 ElementDoubleSidedBit = JPH::uint64(1) << 59;

// 잎 형상 user data가 가리키는 원소다: 원소 번호(부분 순서로 이은 번호 — UE ShapeIndex), 부분
// 번호(0 = 루트), 원소의 충돌 켬(weld 부분은 자식 값과 교집합한 값).
struct ElementTag {
    uint32 index = 0;
    uint32 part = 0;
    CollisionEnabled enabled = CollisionEnabled::NoCollision;
    // 질의 역할이다(BodyShapeElement::simpleQuery·complexQuery — 7.1.29절).
    bool simpleQuery = true;
    bool complexQuery = true;
    // 삼각형 메시 잎인지와 양면인지다(뒷면 모드 — 7.1.29절 PH6d2).
    bool triangleMesh = false;
    bool doubleSided = false;

    // ray·길이 있는 sweep이 뒷면을 건너뛰는 잎인지다(단면 삼각형 메시 — UE CullsBackFaceRaycast).
    bool CullsBackFaces() const noexcept {
        return triangleMesh && !doubleSided;
    }
};

inline JPH::uint64 PackElementUserData(const ElementTag& tag) noexcept {
    return ElementUserDataTag | (tag.simpleQuery ? ElementSimpleQueryBit : 0) |
           (tag.complexQuery ? ElementComplexQueryBit : 0) |
           (tag.triangleMesh ? ElementTriangleMeshBit : 0) |
           (tag.doubleSided ? ElementDoubleSidedBit : 0) |
           (static_cast<JPH::uint64>(tag.part) << ElementPartShift) |
           (static_cast<JPH::uint64>(static_cast<uint8>(tag.enabled)) << ElementEnabledShift) |
           static_cast<JPH::uint64>(tag.index);
}

// user data를 읽는다. 마커가 없으면 거짓이다(compound·감싸기 형상 — 원소 아님).
inline bool UnpackElementUserData(JPH::uint64 data, ElementTag& tag) noexcept {
    if ((data & ElementUserDataTag) == 0) {
        return false;
    }

    tag.index = static_cast<uint32>(data & ElementIndexMask);
    tag.part = static_cast<uint32>((data >> ElementPartShift) & ElementPartMask);
    tag.enabled = static_cast<CollisionEnabled>((data >> ElementEnabledShift) & ElementEnabledMask);
    tag.simpleQuery = (data & ElementSimpleQueryBit) != 0;
    tag.complexQuery = (data & ElementComplexQueryBit) != 0;
    tag.triangleMesh = (data & ElementTriangleMeshBit) != 0;
    tag.doubleSided = (data & ElementDoubleSidedBit) != 0;
    return true;
}

// 주축 관성 하한(가장 큰 주축값에 대한 비 — 관성 배율 0 등으로 0이 된 축이 Jolt 역관성 무한대가
// 되지 않게)이다. UE Chaos는 0 관성을 잠긴 축으로 다루지만 Jolt는 역수를 내므로 아주 작은 값으로
// 둔다.
inline constexpr double MinPrincipalInertiaRatio = 1.0e-6;

// body 형상을 만드는 장면 값이다(물리 설정 — 7.1.15절).
struct BodyShapeOptions {
    // 상자 margin = min(2 × 가장 작은 반폭 × 비율, 상한 cm)(UE ChaosInterfaceUtils.cpp:156).
    double collisionMarginFraction = static_cast<double>(DefaultPhysicsCollisionMarginFraction);
    double collisionMarginMax = static_cast<double>(DefaultPhysicsCollisionMarginMax);
    // body를 처음 만드는 중인지다(CreateBody — deformable 원소는 이때만 Warning을 남긴다, 9.9.1절
    // PH9e2b1).
    bool initialBuild = false;
};

// 삼각형 메시 만들기의 진단이다(9.9.1절 PH9e2b1).
enum class TriangleMeshReport : uint8 {
    // 거부·나눔·버린 삼각형을 Warning으로 남긴다.
    Warn,
    // 남기지 않는다(deformable 원소 다시 만들기 — 거부는 오류로만 돌아온다).
    Quiet
};

// ---- hull·삼각형 메시 안쪽 형상(실행 중 만들기와 쿠킹이 같이 쓴다 — 7.1.30절 PH6e3a) ----

// 거부 Warning을 남긴다(7.1.27·7.1.29절 — 원인과 점·정점 수).
void WarnConvexRejected(const char* reason, usize points) noexcept;
void WarnTriangleMeshRejected(const char* reason, usize vertices) noexcept;

void WarnHeightfieldRejected(const char* reason, uint32 samples) noexcept;

// heightfield 원소 입력 검사다(PhysicsModule 12.2절 — body 경로와 표면 꺼내기가 같이 쓴다): 데이터
// 없음·표본 수 범위 밖·높이 수 ≠ N²·칸 재질 수가 0도 (N − 1)²도 아님·sampleScale이 양수 유한이
// 아님·단위가 아닌 회전이면 원인 글(로그용 영어)이고, 받으면 nullptr이다. Warning은 부르는 쪽이
// 남긴다.
const char* HeightfieldRejection(const BodyShapeElement& element) noexcept;

// HeightfieldRejection의 데이터 검사(원소 칸 — 데이터 없음·회전 — 을 뺀 것)다. 쿠킹이 같이
// 쓴다(12.5절 PH13d).
const char* HeightfieldDataRejection(const HeightfieldData& data) noexcept;

// heightfield 슬롯 재질 테이블 크기다(12.3절 — 칸 번호 uint8 전체, 255는 구멍).
inline constexpr uint32 HeightfieldMaterialCount = 256;

// out을 256칸 슬롯 재질 테이블(번호 = 슬롯)로 채운다. 만들기와 쿠킹 복원이 같이 쓴다(12.5절 PH13d —
// Jolt 직렬화는 재질 목록을 싣지 않는다).
void FillHeightfieldMaterials(JPH::PhysicsMaterialList& out) noexcept;

// heightfield 안쪽 형상이다(12.3절 — data는 HeightfieldDataRejection을 지난 값, center는 Jolt
// offset). 만들기와 쿠킹이 같이 쓴다. 오류: Jolt 생성 실패(InvalidArgument, Warning).
Result<JPH::Ref<JPH::Shape>> CreateHeightfield(const HeightfieldData& data,
                                               const Vec3d& center) noexcept;

// hull을 만들 점(원소 변환을 적용한 Jolt 축 m)과 Jolt convex radius다.
struct HullInput {
    JPH::Array<JPH::Vec3> points;
    float convexRadius = 0.0f;
};

// 원소 공간 점에 원소 변환(center + rotation·p)을 적용하고, scale net에서의 UE margin(scale한 점
// bounds 최소 크기 × 비율, 상한)을 scale 전 공간으로 나눠 radius를 정한다(7.1.27절 — Jolt가 최소
// |scale|을 곱한다). 오류(Warning을 남긴다): 점 부족·회전 무효·비유한 점(InvalidArgument).
Result<HullInput> PrepareHull(Span<const Vec3d> points, const Vec3d& center, const Quatd& rotation,
                              const Vec3d& net, const BodyShapeOptions& options) noexcept;

// hull과 삼각형 메시에 씌우는 scale이다. 부호는 두고 0인 축은 KindaSmallNumber로 바꾼다.
Vec3d HullScale(const Vec3d& scale) noexcept;

// hull 안쪽 형상이다(밀도는 호출자가 정한다). count는 로그의 점 수다. 오류: Jolt 생성
// 실패(InvalidArgument, Warning).
Result<JPH::Ref<JPH::Shape>> CreateHull(const HullInput& input, usize count) noexcept;

// 삼각형 메시 안쪽 형상이다(점에 원소 변환 적용, 기하 앞면 순서 — 7.1.29절). slots가 있으면
// 삼각형마다 슬롯 재질(SlotPhysicsMaterial)을 단다(7.1.32절 PH7b2 — Jolt 메시 재질은 32개까지라
// 쓰는 슬롯을 압축 번호로 바꾸고, 넘으면 32개씩 나눈 메시를 StaticCompound에 담는다).
// Jolt가 버리는 퇴화·중복 삼각형은 빼고 만든다(Warn이면 Warning). 나눈 메시 하나가 모두 빠지면 그
// 메시만 뺀다. 오류(Warn이면 Warning을 남긴다): 정점·index 부족·범위 밖 index·슬롯 수가 삼각형 수와
// 다름·회전 무효·비유한 정점·남은 삼각형 없음·Jolt 실패(InvalidArgument).
Result<JPH::Ref<JPH::Shape>>
CreateTriangleMesh(Span<const Vec3d> vertices, Span<const uint32> indices, Span<const uint16> slots,
                   const Vec3d& center, const Quatd& rotation, TriangleMeshReport report) noexcept;

// Release 구성(UE Shipping)은 실행 중 hull·메시 형상을 만들지 않는다(계획 16.4절 — 쿠킹 형상만
// 복원한다, 7.1.30절 PH6e3a).
inline constexpr bool RuntimeShapeBuilding = ROCKS_BUILD_RELEASE == 0;

// 쿠킹 형상을 어떻게 쓸지다(7.1.30절 PH6e3a).
enum class CookedUse : uint8 {
    // 형식이 맞아 byte를 복원한다.
    Restore,
    // 형식이 달라 점·삼각형 소스로 실행 중 만든다(개발 구성 — 원인 Warning을 남겼다).
    Build,
    // 쓸 수 없다(error — 원인 Warning을 남겼다).
    Reject
};

struct CookedDecision {
    CookedUse use = CookedUse::Reject;
    ErrorCode error = ErrorCode::None;
};

// 원소의 쿠킹 형상을 쓸지 정한다(body 경로와 navmesh 표면 꺼내기가 같이 쓴다 — Navigation
// 4.6절 NV2b). 쿠킹 원소는 center 0·rotation 단위여야 한다(아니면 InvalidArgument). 형식이 다르면
// 다른 첫 필드를 Warning으로 남기고(cache가 있으면 쿠킹 형상마다 한 번), 개발 구성에 소스가
// 있으면 Build, 아니면 Unsupported다. kind는 로그 이름이다.
CookedDecision DecideCooked(const BodyShapeElement& element, bool hasSource,
                            const BodyShapeOptions& options, SharedShapeCache* cache,
                            const char* kind) noexcept;

// 하위 형상 경로(루트부터)의 삼각형 슬롯 번호다(7.1.32절 PH7b2 — 슬롯 재질이 없는 잎이면 거짓).
bool TriangleSlotAt(const JPH::Shape& root, const JPH::SubShapeID& subShape, uint16& slot) noexcept;

// 하위 형상 경로(루트부터)의 삼각형 번호다(4.5절 faceIndex). 삼각형 메시는 원소의 삼각형 번호,
// heightfield는 칸 번호(y·(N−1) + x) × 2 + 칸 안 삼각형(0 또는 1)이다(UE와 같다). 그 밖의 형상은
// NoHitFaceIndex다.
int32 FaceIndexAt(const JPH::Shape& root, const JPH::SubShapeID& subShape) noexcept;

// 쿠킹 형상 byte를 복원한다(형식은 호출자가 확인했다). 오류: 해시 불일치·빈 byte·종류가 expected가
// 아님·Jolt 복원 실패·남는 byte(CorruptData). Warning은 호출자가 남긴다.
Result<JPH::Ref<JPH::Shape>> RestoreCookedShape(const CookedShape& cooked,
                                                JPH::EShapeSubType expected) noexcept;

// 질량 계산 입력이다(BodySettings의 질량 칸 — UE BodyInstance 질량 수정자).
struct BodyMassValues {
    bool overrideMass = false;
    double massOverride = DefaultMassOverrideKilograms;
    double massScale = 1.0;
    // 질량 중심 이동(cm, body 공간 — scale 전)이다.
    Vec3d centerOfMassOffset = Vec3d::Zero();
    Vec3d inertiaTensorScale = Vec3d::One();
};

// body 자유도 잠금이다(UE CreateDOFLock — 7.1.16절). allowed는 Jolt 월드 축 허용 자유도(축 A로
// 재배치)다. constraint면 body 대 월드 Jolt SixDOFConstraint를 건다: 법선 constraintNormal(Rocks
// 단위 벡터 — CustomPlane이 축과 나란하지 않을 때) 평면의 법선 방향
// 이동(lockNormalTranslation)·평면 안 두 축 회전(lockPlaneRotation)을 잠그거나, 모든 자유도를
// 잠근다(lockAll — Jolt 허용 자유도로는 표현할 수 없다, UE도 6축 구속으로 멈춘다).
struct DofLock {
    JPH::EAllowedDOFs allowed = JPH::EAllowedDOFs::All;
    bool constraint = false;
    Vec3d constraintNormal = Vec3d::Zero();
    bool lockNormalTranslation = false;
    bool lockPlaneRotation = false;
    bool lockAll = false;

    // 회전 축 하나라도 잠갔는지다(gyroscopic 힘을 끈다 — Jolt가 그 힘의 각속도를 축 마스크로 거르지
    // 않는다).
    bool LocksRotation() const noexcept;
};

DofLock ResolveDofLock(const BodySettings* settings, SettingsDof projectDefault) noexcept;

// BodySettings(nullptr이면 기본값)의 질량 칸이다.
BodyMassValues MassValuesOf(const BodySettings* settings) noexcept;

// 질량 칸이 유한한지다(비유한 질량·배율·관성 배율·질량 중심 이동은 body를 만들지 않는다 — Jolt
// 질량 assert·NaN 시뮬레이션을 막는다).
bool AreMassValuesValid(const BodyMassValues& mass) noexcept;

// 원소 하나의 Jolt 잎 형상과 자리다(7.1.21·7.1.22절 — 컴포넌트 sweep·overlap이 원소마다 쓴다):
// position·rotation은 body(루트) 원점 기준, partPosition·partRotation은 그 부분 컴포넌트 원점
// 기준(scale을 구운 cm·회전)이다. kind는 원소 종류(impactNormal 규칙의 질의 형상 종류)다. shared면
// shape는 장면 공유 안쪽 형상을 감싼 body 몫이고 sharedKey가 그 캐시 키다(7.1.30절 — body를 놓은 뒤
// SharedShapeCache::Release).
struct ElementShape {
    JPH::RefConst<JPH::Shape> shape;
    Vec3d position = Vec3d::Zero();
    Quatd rotation = Quatd::Identity();
    Vec3d partPosition = Vec3d::Zero();
    Quatd partRotation = Quatd::Identity();
    BodyGeometryKind kind = BodyGeometryKind::None;
    // 원소의 단순 질의 역할이다(컴포넌트 자기 형상 질의는 단순 역할만 쓴다 — 7.1.29절).
    bool simpleQuery = true;
    uint32 index = 0;
    uint32 part = 0;
    bool shared = false;
    SharedShapeKey sharedKey;
};

// Jolt MeshShape 하나의 재질 수 상한이다(삼각형 재질 index 5 bit — MeshShape.h:212
// FLAGS_MATERIAL_BITS, 넘으면 MeshShapeSettings가 실패한다 — MeshShape.cpp:161–164).
inline constexpr usize MaxMeshShapeMaterials = MaxCookedTriangleSlots;

// 삼각형 슬롯별 재질 테이블이다(7.1.32절 PH7b2 — UE 복잡 재질 목록, 슬롯 번호로 고른다).
struct TriangleMaterialTable {
    explicit TriangleMaterialTable(Allocator& allocator) noexcept : slots(allocator) {
    }

    Array<BodyMaterial> slots;
};

// 부분의 슬롯별 물리 재질 마스크 표다(14.8절). 칸이 null이면 마스크가 없는 슬롯이다.
struct TriangleMaskTable {
    explicit TriangleMaskTable(Allocator& allocator) noexcept : slots(allocator) {
    }

    Array<SharedPtr<const TriangleMaterialMask>> slots;
};

// Jolt 메시 삼각형이 단 슬롯 재질이다(7.1.32절 PH7b2 — 컴포넌트 머티리얼 슬롯 번호만 담는다, 값은
// 부분 테이블에서 고른다). Rocks가 만드는 형상에서 기본이 아닌 Jolt 재질은 이것뿐이다.
class SlotPhysicsMaterial final : public JPH::PhysicsMaterial {
public:
    explicit SlotPhysicsMaterial(uint16 slot) noexcept : slot_(slot) {
    }

    uint16 Slot() const noexcept {
        return slot_;
    }

private:
    uint16 slot_;
};

// body 부분 하나(0 = 루트, 그 뒤 weld 자식 — 7.1.22절)다: 원소 범위, 루트 기준 상대
// transform(루트는 항등 — scale 포함), 질량 칸(그 부분 body 값 — UE 원래 body별 질량), 질의·접촉
// hit가 내는 컴포넌트·Actor. welded면 원소 충돌 켬을 collisionEnabled(자식 실효 값)와 교집합해
// 굽는다.
struct ShapePart {
    usize first = 0;
    usize count = 0;
    Transform relative;
    bool welded = false;
    // 떼었지만 형상을 다시 만들지 못해 원소가 형상에 남은 부분이다(7.1.22절). 충돌, 질량, 질의에서
    // 빠진다.
    bool detached = false;
    CollisionEnabled collisionEnabled = CollisionEnabled::QueryAndPhysics;
    BodyMassValues mass;
    ObjectHandle component;
    ObjectHandle actor;
    // 부분 필터 값이다(7.1.24절 — 원래 body의 object type·응답 묶음·알림 마커와 그로 만든 층). 루트
    // 부분의 응답 묶음은 body 칸 것이다.
    CollisionChannel objectType = CollisionChannel::WorldStatic;
    uint32 responseSet = 0;
    bool notifyContacts = false;
    JPH::ObjectLayer layer = 0;
    // 부분 물리 재질 값이다(7.1.31절 PH7a1 — 밀도·질량 거듭제곱·접촉 결합).
    BodyMaterial material;
    // 삼각형 슬롯별 재질 테이블이다(7.1.32절 PH7b2 — 없으면 모든 삼각형이 material). 만든 뒤 바꾸지
    // 않는다 (바꿀 때는 새 테이블로 갈아 끼운다 — 부분 값을 복사해도 나눠 쥔다).
    SharedPtr<const TriangleMaterialTable> triangleMaterials;
    // 슬롯별 마스크 표다(없으면 마스크를 쓰지 않는다). 재질 테이블처럼 만든 뒤 바꾸지 않는다.
    SharedPtr<const TriangleMaskTable> triangleMasks;
    // physics asset body 번호·뼈 이름·body별 overlap이다(PhysicsModule 9.4절 — 루트 부분은
    // BodyCreateDesc 값, weld 자식은 컴포넌트 body라 NoBodyIndex·None).
    int32 bodyIndex = NoBodyIndex;
    Name boneName;
    bool multiBodyOverlap = false;
};

// body 형상이다: inner는 원소 묶음(질량 중심 감싸기 전), mixedCollision은 잎의 충돌 켬이 서로
// 다른지다(그런 body는 Jolt manifold reduction을 끈다 — 합친 manifold는 하위 형상 ID 하나만 남겨
// 원소별 probe 판정이 섞인다, Body.h:88-91, 7.1.21절).
struct BodyShape {
    JPH::RefConst<JPH::Shape> inner;
    bool mixedCollision = false;
};

// 원소 값·부분·월드 scale·장면 값·body 운동으로 body 형상을 만든다(MakeJoltShape). elements는 원소
// 잎 형상을 받는다(질량 계산이 쓴다 — null이 아니어야 한다). 오류: MakeJoltShape와 같다.
// shared가 null이 아니면 hull·삼각형 메시 안쪽 형상을 그 캐시에서 나눈다(7.1.30절 — 실패해도
// elements에 들어간 원소의 키를 호출자가 놓는다).
Result<BodyShape> MakeBodyShape(Span<const BodyShapeElement> geometry, Span<const ShapePart> parts,
                                const Vec3d& scale, const BodyShapeOptions& options,
                                BodyMotion motion, Array<ElementShape>* elements,
                                SharedShapeCache* shared) noexcept;

// 버리는 원소 형상 배열의 공유 키를 놓는다(7.1.30절): 감싸기 참조를 먼저 놓고 공유 원소의 키마다
// SharedShapeCache::Release를 부른 뒤 배열을 비운다. 같은 감싸기를 쥔 다른 형상(body·compound)을
// 먼저 놓아야 쓰지 않는 항목이 지워진다. cache가 null이면 비우기만 한다.
void ReleaseElementShapes(SharedShapeCache* cache, Array<ElementShape>& elements) noexcept;

// 범위를 나갈 때 배열에 남은 원소 형상을 ReleaseElementShapes로 놓는다(만들기 실패 경로 — 성공해
// 칸으로 옮긴 배열은 비어 무동작). 형상을 쥔 지역 값보다 먼저 선언해야(나중에 소멸) 한다.
class ElementShapeReleaser {
public:
    ElementShapeReleaser(SharedShapeCache& cache, Array<ElementShape>& elements) noexcept
        : cache_(cache), elements_(elements) {
    }

    ~ElementShapeReleaser() {
        ReleaseElementShapes(&cache_, elements_);
    }

    ElementShapeReleaser(const ElementShapeReleaser&) = delete;
    ElementShapeReleaser& operator=(const ElementShapeReleaser&) = delete;

private:
    SharedShapeCache& cache_;
    Array<ElementShape>& elements_;
};

// 형상 묶음의 하위 형상 ID가 가리키는 원소 마커 user data다(7.1.30절): 루트에서 compound·감싸기를
// 따라 내려가며 처음 만나는 마커 값이다(공유 안쪽 형상은 마커가 없고 body 감싸기가 가진다 — Jolt
// GetSubShapeUserData는 잎 값이라 쓰지 않는다). 마커가 없으면 0이다.
JPH::uint64 ElementUserDataAt(const JPH::Shape& shape, const JPH::SubShapeID& subShape) noexcept;

// 하위 형상 ID가 가리키는 잎 형상과 그 월드 자리·배율이다. compound·감싸기를 모두 지나 내려가고,
// subShape는 잎에서 본 ID로 바뀐다.
JPH::TransformedShape LeafTransformedShapeAt(const JPH::TransformedShape& root,
                                             JPH::SubShapeID& subShape) noexcept;

// 원소의 실효 역할이다(motionRule을 body 운동에 적용한 값 — 7.1.29절 PH6d1b).
struct ElementRoles {
    bool simpleQuery = true;
    bool complexQuery = true;
    bool contributeToMass = true;
};

// element를 motion인 body에 둘 때의 역할이다.
ElementRoles EffectiveElementRoles(const BodyShapeElement& element, BodyMotion motion) noexcept;

// body 질량 결과다: properties는 합친 질량·관성(질량 중심 기준, Jolt 축·단위), shape는 inner를 합친
// 질량 중심으로 옮긴 형상(body에 넣는다 — 옮김이 0이면 inner), shift는 inner 질량 중심에서 옮긴
// 양(Jolt m — 형상 교체가 필요한지 비교한다).
struct BodyMass {
    JPH::MassProperties properties;
    JPH::RefConst<JPH::Shape> shape;
    JPH::Vec3 shift = JPH::Vec3::sZero();
};

// 관성(Jolt 텐서)의 UE 주값(Rocks 축, kg·cm²)이다(UE GetLocalInertiaTensor — Chaos
// TransformToLocalSpace, 7.1.21절): 거의 대각이면 축 대각, 아니면 UE 식의 고유값(m00 최대, m11
// 최소, m22 가운데).
Vec3d PrincipalInertia(const JPH::Mat44& inertia) noexcept;

// UE 질량 규칙으로 body 질량을 만든다(UE BodyUtils::ApplyMassPropertiesModifiers — 7.1.15절,
// weld는 UpdateMassProperties의 원래 body별 계산 + Chaos Combine — BodyInstance.cpp:3422-3480,
// 7.1.22절). 부분마다: 그 부분 잎(재질 밀도 — 질량에 넣지 않는 원소는 밀도 0)의 균일 밀도 질량 →
// 거듭제곱·배율(또는 덮어쓰기)·하한 1 g → 관성 × 비율 → 관성 배율(Chaos ScaleInertia, 질량 미포함)
// → 질량 중심 이동(relative 회전 · (relative scale ⊙ 루트 scale)로 옮김 — UE
// MassModifierTransform)과 축별 대각 보정(m·d² — UE p.ComNudgeAffectsInertia). 부분이 여럿이면
// 질량을 더하고 질량 가중 질량 중심에 평행축 정리로 관성을 합친다(질량에 넣는 원소가 없는 부분은
// 빠진다). 루트만이면 원시 질량은 inner 값이고 0이면 UE 대체값이다(7.1.21절 — 부분이 모두 빠져도
// 같다). scale은 루트 월드 scale이다.
BodyMass ComputeBodyMass(const JPH::RefConst<JPH::Shape>& inner, Span<const ElementShape> elements,
                         Span<const ShapePart> parts, const Vec3d& scale) noexcept;

// 원소 값(scale 전 cm)·부분(루트 + weld 자식 — 7.1.22절, 부분 원소는 루트 scale ⊙ relative scale로
// 크기를 굽고 중심은 relative를 거쳐 루트 scale을 곱한다 — UE GetFinalScaled(Scale3D,
// RelativeTM))과 월드 scale로 Jolt 형상을 만든다(어댑터 경계 4절 UE scale 규칙,
// PhysicsModule 7.1.3·7.1.21절): 원소마다 UE GetFinalScaled로 크기를 굽고(box 반폭 × |scale| 원소
// 축별, 구 반경 × min |scale|, 캡슐·테이퍼드 캡슐 반높이 × |Z|·반경 × max(|X|, |Y|)), 중심 ×
// scale에 둔다. 원소 하나(중심 0·회전 없음)는 그 형상, 이동·회전이 있으면 RotatedTranslatedShape,
// 둘 이상은 StaticCompoundShape다. hull·삼각형 메시는 안쪽 형상을 늘 body 몫 ScaledShape로 감싸고
// (scale 1도 — 7.1.30절, shared가 있으면 안쪽을 나눈다 — 그때 elements가 있어야 한다) 마커는
// 감싸기에 둔다. 잎 형상 user data는 PackElementUserData, 밀도는 재질 밀도(contributeToMass
// 거짓이면 0)다. 0인 scale 축은 KindaSmallNumber로 바꾼다 — 크기 0은 거부하지 않는다(UE처럼 body를
// 만든다). elements가 null이 아니면 잎 형상을 그 끝에 더한다. 질량에 넣는 원소가 없으면 질량 중심을
// 원점에 둔다(UE 대체값). 원소 역할·질량 참여는 motion에 따른 실효 값이다(EffectiveElementRoles).
// 오류: 원소 없음·원소 수 > BodyGeometryMaxElements·모르는 종류·비유한 값·정규화할 수 없는
// 회전·Jolt 형상 실패(InvalidArgument), 할당 실패.
Result<JPH::RefConst<JPH::Shape>>
MakeJoltShape(Span<const BodyShapeElement> geometry, BodyMotion motion, Span<const ShapePart> parts,
              const Vec3d& scale, const BodyShapeOptions& options, Array<ElementShape>* elements,
              bool* mixedCollision = nullptr, SharedShapeCache* shared = nullptr) noexcept;

// 질의 형상(cm)으로 Jolt 형상을 stack에 만들어 body(const JPH::Shape&)를 부르고 그 결과를 돌려준다
// (PhysicsModule 7.1.8절 — 질의마다 힙에 할당하지 않는다, Jolt SetEmbedded). UE FCollisionShape
// 그대로다: 상자는 convex radius 0(정확한 상자), 구는 반경, 캡슐은 원통 반길이 max(반높이 − 반경,
// KindaSmallNumber)(UE GetCapsuleAxisHalfLength). 상자 반폭·반경은 KindaSmallNumber 이상으로
// 올린다. 원기둥(Rocks 추가 — CylinderShape 4.5절 CY2)은 convex radius 0(정확한 원기둥)이고 반경·
// 반높이를 KindaSmallNumber 이상으로 올린다. 형상은 body 호출 동안만 산다. 오류(body를 부르지
// 않는다): Line·비유한 값(InvalidArgument).
template <class Body>
Result<bool> WithJoltQueryShape(const CollisionShape& shape, Body&& body) noexcept {
    const bool finite = math::IsFinite(shape.halfExtent.x) && math::IsFinite(shape.halfExtent.y) &&
                        math::IsFinite(shape.halfExtent.z) && math::IsFinite(shape.radius) &&
                        math::IsFinite(shape.halfHeight);
    if (!finite) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const double tiny = math::KindaSmallNumber<double>;
    switch (shape.kind) {
    case CollisionShapeKind::Box: {
        const Vec3d half(math::Max(math::Abs(shape.halfExtent.x), tiny),
                         math::Max(math::Abs(shape.halfExtent.y), tiny),
                         math::Max(math::Abs(shape.halfExtent.z), tiny));
        // 질의 상자는 모서리를 둥글리지 않는다(UE 질의도 정확한 상자다).
        JPH::BoxShape box(ToJoltHalfExtents(half), 0.0f);
        box.SetEmbedded();
        return body(static_cast<const JPH::Shape&>(box));
    }

    case CollisionShapeKind::Sphere: {
        JPH::SphereShape sphere(ToJoltLength(math::Max(shape.radius, tiny)));
        sphere.SetEmbedded();
        return body(static_cast<const JPH::Shape&>(sphere));
    }

    case CollisionShapeKind::Capsule: {
        const double radius = math::Max(shape.radius, tiny);
        const double cylinderHalf = math::Max(shape.halfHeight - radius, tiny);
        // 축: Rocks +Z → Jolt +Y(A)라 형상 회전이 없다.
        JPH::CapsuleShape capsule(ToJoltLength(cylinderHalf), ToJoltLength(radius));
        capsule.SetEmbedded();
        return body(static_cast<const JPH::Shape&>(capsule));
    }

    case CollisionShapeKind::Cylinder: {
        // 질의 원기둥은 모서리를 둥글리지 않는다(convex radius 0). 축: Rocks +Z → Jolt +Y(A).
        JPH::CylinderShape cylinder(ToJoltLength(math::Max(shape.halfHeight, tiny)),
                                    ToJoltLength(math::Max(shape.radius, tiny)), 0.0f);
        cylinder.SetEmbedded();
        return body(static_cast<const JPH::Shape&>(cylinder));
    }

    case CollisionShapeKind::Line:
        break;
    }

    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

// 실효 충돌과 운동 종류로 object 층을 만든다(6.1절 bit 배치, 7.1.3·7.1.6절): 채널 = object type,
// 운동 묶음 = Static·Moving(실효 충돌 켬이 시뮬레이션을 안 하면 QueryOnly), 참여 마커는 실효 충돌
// 켬에서, 응답 묶음 색인은 responseSet(ResponseSetTable::Acquire가 준 값).
JPH::ObjectLayer ObjectLayerFor(const ResolvedCollision& collision, BodyMotion motion,
                                uint32 responseSet) noexcept;

// 충돌 켬·object type으로 같은 층을 만든다(부분 층 — 7.1.24절).
JPH::ObjectLayer ObjectLayerFor(CollisionEnabled enabled, CollisionChannel objectType,
                                BodyMotion motion, uint32 responseSet) noexcept;

// 운동 종류를 Jolt로 바꾼다.
JPH::EMotionType ToJoltMotion(BodyMotion motion) noexcept;

} // namespace rocks::physics
