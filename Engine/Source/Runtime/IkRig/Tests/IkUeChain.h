#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <IkRig/CcdIkJoint.h>

// UE 5.8 AnimationCore의 사슬 풀이를 그대로 옮긴
// 것이다(Engine/Source/Runtime/AnimationCore/Private/ FABRIK.cpp, CCDIK.cpp). 엔진의 구현과 견주는
// 데만 쓴다.
namespace rocks::ik_test {

// SolveFabrik이다. lengths[i]는 i-1에서 i까지다.
void ReferenceSolveFabrik(Span<Vec3d> joints, Span<const double> lengths, const Vec3d& target,
                          double precision, int32 maxIterations) noexcept;

// SolveCCDIK다. UE는 첫 요소의 부모를 사슬의 0번에 넣고 돌리지 않으므로 여기서는 그것을 뺐다.
// limit는 한 번에 도는 각이다(라디안). 합의 한도는 없다.
void ReferenceSolveCcd(Span<CcdIkJoint> joints, const Vec3d& target, double precision,
                       int32 maxIterations, bool startsFromTail, double limit) noexcept;

} // namespace rocks::ik_test
