#pragma once

#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <FoliageTools/Placement/FoliageTraceSegment.h>

namespace rocks {

// 구 모양 붓 안의 자리 하나를 고르게 뽑아, 그 자리에서 붓을 법선 방향으로 뚫는 선분을
// 준다(Docs/Design/ Foliage 9.4절 — UE GetRandomVectorInBrush). 선분을 따라 처음 닿은 면이 놓을
// 자리의 후보다. 가장자리 에서도 길이의 반은 반지름의 √0.001배 이상이라, 조금 울퉁불퉁한 면을
// 놓치지 않는다. UE는 한 축의 양 끝에 후보가 몰리지만 여기서는 원 안에서 고르다.
//
// normal은 단위 벡터이고 radius(cm)는 0 이상이다. 난수를 두 번 쓴다.
//
// 사용 예:
//   const FoliageTraceSegment segment = RandomSegmentInBrush(center, normal, 250.0, random);
//   auto hit = tracer.Trace(segment.start, segment.end);
ROCKS_FOLIAGETOOLS_API FoliageTraceSegment RandomSegmentInBrush(const Vec3d& center,
                                                                const Vec3d& normal, double radius,
                                                                RandomStream& random) noexcept;

} // namespace rocks
