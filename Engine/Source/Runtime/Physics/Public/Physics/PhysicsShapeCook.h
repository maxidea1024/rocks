#pragma once

#include <Collision/CookedShapeFormat.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Physics/PhysicsSettings.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/HeightfieldData.h>

// 쿠킹 형상 API다(Docs/Design/PhysicsModule 7.1.30절 PH6e3a·12.5절 PH13d, 계획 16.4절 cook — PC05).
// 쿠커·도구가 hull·삼각형 메시·heightfield의 안쪽 물리 형상을 미리 만들어 직렬화하고, 실행 중 body
// 경로는 형식이 맞으면 복원해 쓴다(BodyShapeElement::cooked). 쿠킹 함수는 모든 구성에서
// 동작한다(도구 함수 — 실행 중 body 경로는 부르지 않는다, Release는 body 경로가 실행 중 만들기를
// 거부한다).
//
// 사용 예(쿠커):
//   CookedShape cooked(allocator);
//   if (auto made = CookConvexShape(meshSpacePoints, settings, cooked); !made) { ... }
//   // cooked.format·cooked.bytes를 쿠킹 패키지에 쓴다(PH6e3b)
//
// 스레드: 쿠킹 함수는 어느 스레드에서나 부를 수 있다(호출마다 물리 라이브러리 프로세스 자원 참조를
// 쥔다). 형식 함수는 순수 함수다.
namespace rocks {

// 형식 식별 값이다(CookedShapeFormat — 바꾸면 그 판의 쿠킹 형상은 모두 거부된다).
// 물리 라이브러리 원본 commit의 앞 64 bit다(Engine/Source/ThirdParty/Jolt/ThirdParty.json —
// v5.7.0 cf16769bb0ede9c45d57d06068ff0689e9702f5c).
inline constexpr uint64 PhysicsLibraryCommit = 0xcf16769bb0ede9c4ull;
// Rocks 수정 판이다(Engine/Source/ThirdParty/Jolt/Rocks.patch 중 형상 직렬화·형상 생성에 닿는
// 수정을 바꾸면 올린다 — constraint motor 한도 같은 solver 수정은 쿠킹 형상과 무관해 그대로 둔다).
// 판 2: heightfield 칸 구멍(HeightFieldShape 직렬화에 구멍 재질 번호 — PhysicsModule 12.3절 PH13).
inline constexpr uint32 PhysicsLibraryPatch = 2;
// 어댑터 쿠킹 schema 판이다(직렬화 대상·hull·메시 라이브러리 설정 값·byte 배치를 바꾸면 올린다).
// 쿠킹 삼각형 메시 하나가 실을 수 있는 머티리얼 슬롯 수다(Jolt MeshShape 삼각형 재질 index 5 bit —
// PhysicsModule 7.1.32절 PH7b2b).
inline constexpr usize MaxCookedTriangleSlots = 32;

// 판 2: 쿠킹 삼각형 메시가 삼각형 슬롯 재질 index를 싣는다(PhysicsModule 7.1.32절 PH7b2b).
// 판 3: 쿠킹 삼각형 메시가 삼각형마다 원래 번호를 싣는다(4.5절 faceIndex).
inline constexpr uint32 PhysicsCookSchema = 3;
// 축 사상 판이다(축 A — Rocks X → 라이브러리 Z, Y → X, Z → Y, 어댑터 경계 2절).
inline constexpr uint32 PhysicsCookAxisMapping = 1;
// 단위 변환 판이다(cm → m — Core UnitConversion).
inline constexpr uint32 PhysicsCookUnitConversion = 1;

// 이 실행 파일의 쿠킹 형상 형식이다(margin 설정은 cook parameter — hull convex radius를 정한다).
//
// 사용 예:
//   const CookedShapeFormat current = CurrentCookedShapeFormat(settings.collisionMarginFraction,
//                                                              settings.collisionMarginMax);
ROCKS_PHYSICS_API CookedShapeFormat CurrentCookedShapeFormat(float collisionMarginFraction,
                                                             float collisionMarginMax) noexcept;

// 두 형식에서 처음 다른 필드 이름이다(진단 — 같으면 nullptr). compareMargin이 거짓이면 margin
// 설정을 보지 않는다(삼각형 메시 — radius가 없다). float는 bit 값으로 비교한다.
//
// 사용 예:
//   if (const char* field = CookedShapeFormatMismatch(cooked.format, current, true)) { ... }
ROCKS_PHYSICS_API const char* CookedShapeFormatMismatch(const CookedShapeFormat& cooked,
                                                        const CookedShapeFormat& current,
                                                        bool compareMargin) noexcept;

// convex 원소 점(메시 공간 cm — 원소 transform을 구운 값, 7.1.27절)으로 hull을 만들어 out에
// 직렬화한다(out.bytes를 비우고 채운다, out.format = 이 실행 파일 형식, out.hash = byte 해시).
// convex radius는 scale 1의 UE margin(점 bounds 최소 크기 × collisionMarginFraction, 상한
// collisionMarginMax)이다. 오류(점 거부는 Warning을 남긴다 — 실행 중 hull과 같은 규칙): 점
// 부족·비유한 점·hull 생성 실패(InvalidArgument), 물리 라이브러리 프로세스 자원 참조
// 실패(라이브러리와 이 실행 파일의 정의 불일치 InvalidArgument), 할당 실패(OutOfMemory).
ROCKS_PHYSICS_API Result<void> CookConvexShape(Span<const Vec3d> points,
                                               const PhysicsSettings& settings,
                                               CookedShape& out) noexcept;

// 삼각형 메시(메시 공간 cm 정점, 기하 앞면 순서 index — 7.1.29절)를 만들어 out에 직렬화한다.
// out.format의 margin은 settings 값이다(메시 비교는 margin을 보지 않는다). 오류(거부는 Warning을
// 남긴다 — 실행 중 메시와 같은 규칙): 정점·index 부족·범위 밖 index·비유한 정점·라이브러리
// 실패(InvalidArgument), 물리 라이브러리 프로세스 자원 참조 실패(정의 불일치 InvalidArgument),
// 할당 실패(OutOfMemory).
//
// slots가 있으면(삼각형마다 컴포넌트 머티리얼 슬롯 — PhysicsModule 7.1.32절 PH7b2b) 삼각형 재질
// index를 함께 굽고 out.materialSlots에 압축 번호 → 슬롯 테이블을 둔다. 쓰는 슬롯이 Jolt 메시 재질
// 한도(32)를 넘으면 슬롯 없이 굽고 Warning이다(실행 중에는 소스 삼각형이 나눠 만든다 — 쿠킹은 메시
// 하나).
ROCKS_PHYSICS_API Result<void> CookTriangleMeshShape(Span<const Vec3d> vertices,
                                                     Span<const uint32> indices,
                                                     const PhysicsSettings& settings,
                                                     CookedShape& out,
                                                     Span<const uint16> slots = {}) noexcept;

// heightfield(PhysicsModule 12장 — 표본·칸 재질·구멍)를 만들어 out에 직렬화한다(12.5절 PH13d — 위
// 쿠킹 함수와 같은 계약). 쿠킹 형상은 원소 공간 원점이다(쿠킹 원소는 center 0·회전 단위 — 지형은
// body 자리로 둔다). out.materialSlots는 비운다(칸 번호가 곧 슬롯이다 — 복원이 256칸 테이블을
// 단다). out.format의 margin은 settings 값이다(heightfield 비교는 margin을 보지 않는다).
// 오류(거부는 Warning을 남긴다 — 실행 중 heightfield와 같은 규칙): 표본 수 범위 밖·높이·칸 재질
// 배열 길이· sampleScale·라이브러리 실패(InvalidArgument), 물리 라이브러리 프로세스 자원 참조
// 실패(정의 불일치 InvalidArgument), 할당 실패(OutOfMemory).
//
// 사용 예(지형 쿠커 — Terrain TN12):
//   CookedShape cooked(allocator);
//   if (auto made = CookHeightfieldShape(collisionHeights, settings, cooked); !made) { ... }
ROCKS_PHYSICS_API Result<void> CookHeightfieldShape(const HeightfieldData& data,
                                                    const PhysicsSettings& settings,
                                                    CookedShape& out) noexcept;

} // namespace rocks
