#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MeshSource/MeshSource.h>
#include <PhysicsAssets/SimpleCollision.h>

// 기본 도형 기하다(Docs/Design/RocksStrata 36.3절 24 STD228 — UE `/Engine/BasicShapes` 도형의
// 크기·축 관례, 기하는 Rocks가 짓는다). 도형 원본 임포터(BasicShapeImporter)와 시험이 쓴다.
namespace rocks {

// 기본 도형이다. 앞의 다섯은 UE Shapes 분류 순서이고, ShaderBall은 머티리얼 미리보기의 셰이더
// 볼이다(Docs/Design/MaterialEditor 12.5절 MED36 — 배치 목록에는 없다).
enum class BasicShape : uint8 {
    Cube,
    Sphere,
    Cylinder,
    Cone,
    Plane,
    ShaderBall
};

inline constexpr uint32 BasicShapeCount = 6;

// 도형 크기(cm — 한 변·지름·높이)와 반 크기다(원점이 중심).
inline constexpr float BasicShapeSize = 100.0f;
inline constexpr float BasicShapeHalfSize = 50.0f;
// 둥근 도형 둘레 조각 수(Sphere 경도·Cylinder·Cone 옆)와 Sphere 위도 조각 수다.
inline constexpr uint32 BasicShapeSides = 32;
inline constexpr uint32 BasicShapeSphereRings = 16;
// 머티리얼 슬롯 이름이다(슬롯 하나 — 머티리얼은 비운다, STD228).
inline constexpr StringView BasicShapeSlotName = "Material";

// shape의 이름("Cube" …)이다(원본 shape 값·에셋 이름).
ROCKS_MESHTOOLS_API StringView BasicShapeName(BasicShape shape) noexcept;

// name(대소문자 구분 — 원본 값)의 도형을 out에 쓴다. 모르는 이름이면 거짓이다(out 그대로).
ROCKS_MESHTOOLS_API bool FindBasicShape(StringView name, BasicShape& out) noexcept;

// shape의 메시를 빈 mesh에 짓는다(36.3절 24 STD228): 정점(위치 공유)·코너(법선 `Normal`·UV
// `TexCoord` 채널 0)·변·다각형 묶음 하나(`MaterialSlotName` = BasicShapeSlotName)·다각형(바깥에서
// 보아 앞면 — RenderBase 11.3절 부호)·삼각형(다각형마다 0번 코너 부채꼴). 끝에 ValidateMeshSource를
// 통과한다.
//
// 오류: mesh가 비어 있지 않으면 InvalidArgument, 할당 실패, 검증 실패는 ValidateMeshSource의
// 오류(계약 위반 — 생기면 버그다).
//
// 사용 예:
//   MeshSource mesh(allocator);
//   if (auto built = BuildBasicShapeMesh(BasicShape::Sphere, mesh); !built) { ... }
ROCKS_MESHTOOLS_API Result<void> BuildBasicShapeMesh(BasicShape shape, MeshSource& mesh) noexcept;

// shape의 단순 충돌을 빈 collision·convexes에 쓴다(STD228): Cube 상자(크기 100), Sphere 구(반지름
// 50), Plane 두께 0 상자(100 × 100 × 0), Cylinder·Cone·ShaderBall 볼록 하나(둘레 점과 그 hull
// 삼각형 — 바깥 감김, convexes[0]이 collision.convexes[0]의 점·index다).
//
// 오류: collision·convexes가 비어 있지 않으면 InvalidArgument, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> BuildBasicShapeCollision(BasicShape shape,
                                                          SimpleCollision& collision,
                                                          Array<ConvexGeometry>& convexes) noexcept;

} // namespace rocks
