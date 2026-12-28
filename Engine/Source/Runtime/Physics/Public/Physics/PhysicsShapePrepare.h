#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Physics/PhysicsSettings.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

// 실행 중에 만든 원소의 물리 형상을 미리 만들어 element.prepared에 넣는다(Docs/Design/DynamicMesh
// 2.5절). 큰 메시의 형상을 작업 스레드에서 만들고, 끝난 원소를 게임 스레드에서 body에 넣을 때 쓴다.
//
// element: runtimeSource인 Convex나 deformable인 TriangleMesh다. 에셋에서 온 원소는 쿠킹 형상을
//   쓴다.
// scale: 원소를 넣을 body의 월드 scale이다. hull의 둥근 모서리 크기를 정한다. body의 scale이
//   달라 그 크기가 바뀌면 body를 만들 때 hull을 다시 만든다. 삼각형 메시는 scale과 관계없다.
// settings: 장면과 같은 물리 설정이다.
//
// 오류: 받지 않는 원소와 body 만들기가 거부하는 점·삼각형은 InvalidArgument(까닭은 Warning), 할당
// 실패 OutOfMemory. 실패하면 element는 그대로다.
//
// 스레드: 어느 스레드에서나 부른다. 원소의 소스를 넘긴 뒤 바꾸지 않아야 한다. 형상 객체는 소스의
// allocator로 잡으므로 그 allocator는 여러 스레드에서 쓸 수 있어야 한다.
//
// 사용 예(작업 스레드):
//   BodyShapeElement element = BodyShapeElement::DeformableTriangleMesh(triangles);
//   if (!CanPrepareBodyShape(element)) { return Result<void>::Success(); }
//   if (auto made = PrepareBodyShape(element, scale, settings); !made) { return made; }
//   // 게임 스레드: geometry.Add(element);
ROCKS_PHYSICS_API Result<void> PrepareBodyShape(BodyShapeElement& element, const Vec3d& scale,
                                                const PhysicsSettings& settings) noexcept;

// PrepareBodyShape가 받는 원소인지다: 소스가 있는 runtimeSource Convex와 deformable TriangleMesh.
// 상자·구처럼 값만 있는 원소와 에셋의 원소는 거짓이고, 그대로 body에 넣는다.
//
// 스레드: 어느 스레드에서나 부른다.
ROCKS_PHYSICS_API bool CanPrepareBodyShape(const BodyShapeElement& element) noexcept;

} // namespace rocks
