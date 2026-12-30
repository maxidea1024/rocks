#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Physics/PhysicsSettings.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

// 충돌 원소의 표면 삼각형을 꺼낸다(Docs/Design/Navigation 4.6절 NV2b·ND8 — UE는 Chaos convex·
// 삼각형 메시에서 꺼낸다, RecastNavMeshGenerator.cpp:394–543). navmesh 수집이 쓴다.
//
// - Convex: 점의 hull 삼각형, 또는 쿠킹 형상을 복원한 hull 삼각형.
// - TriangleMesh: 원소 삼각형 그대로, 또는 쿠킹 형상을 복원한 메시 삼각형.
// - Heightfield: 칸마다 두 삼각형(대각선 (x, y)–(x + 1, y + 1)), 구멍 칸은 뺀다(PhysicsModule
//   12.5절 — 원천 표본에서 꺼내므로 Release에서도 된다, 정점은 표본마다 하나).
// 결과는 원소 공간(center·rotation을 적용한 scale 전 cm)이고 vertices·indices 뒤에 더한다(index는
// 더하기 전 vertices 수부터). 감김은 대수 cross(v1 − v0, v2 − v0)가 바깥(앞면)을 향한다. 정점은
// 삼각형 사이에 공유되지 않을 수 있다(hull·쿠킹 형상은 삼각형마다 꼭짓점 셋). 원천 삼각형 메시의
// 퇴화 삼각형은 그대로 남는다(쿠킹 형상은 쿠킹 때 걸러져 있다).
//
// 쿠킹 형상 규칙은 body 경로와 같다(PhysicsModule 7.1.30절): 형식이 settings 값과 맞으면 복원하고,
// 다르면 Warning(부를 때마다) 뒤 개발 구성은 점·삼각형 원천으로 만들고 Release·원천 없음은
// 거부한다. Release가 점으로 hull을 만드는 것은 RuntimeConvex(runtimeSource) 원소뿐이다. 쿠킹
// 형상이 없는 삼각형 메시는 Release에서도 원천 삼각형을 낸다(Jolt 형상을 만들지 않으므로 — body
// 경로는 거부한다).
//
// 오류(Warning을 남긴다): 다른 원소 종류·점 부족·비유한 값·hull 실패·index가 uint32를 넘음·쿠킹
// 원소의 center·rotation(InvalidArgument), 쿠킹 형상
// 형식 불일치에 쓸 원천 없음·Release 실행 중 만들기(Unsupported), 쿠킹 byte 손상(CorruptData),
// 할당 실패(OutOfMemory). 실패하면 배열은 부른 앞의 크기로 돌아간다.
//
// 사용 예:
//   Array<Vec3d> vertices(allocator);
//   Array<uint32> indices(allocator);
//   if (auto extracted = ExtractBodyElementSurface(element, settings, vertices, indices);
//       !extracted) { ... }
//
// 스레드: 어느 스레드에서나 부를 수 있다(호출마다 물리 라이브러리 프로세스 자원 참조를 쥔다).
ROCKS_PHYSICS_API Result<void> ExtractBodyElementSurface(const BodyShapeElement& element,
                                                         const PhysicsSettings& settings,
                                                         Array<Vec3d>& vertices,
                                                         Array<uint32>& indices) noexcept;

} // namespace rocks
