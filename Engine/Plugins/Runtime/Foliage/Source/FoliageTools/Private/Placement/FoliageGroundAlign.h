#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

class FoliagePaintType;
class FoliagePlacementRules;
class FoliageSurfaceTracer;
class FoliageSurfaceVisitor;
struct FoliageInstance;
struct FoliageSurfaceHit;
struct FoliageSurfaceQuery;

// 이미 놓은 식생을 hit에 다시 맞출 때 쓸 월드 법선이다. 종류가 둘레의 법선을 섞으면 섞는다. query는
// hit를 찾은 질의이고, 식생 가까이에서 시작한 짧은 것이다. visitor는 hit를 찾을 때 쓴 것이다. 오류:
// 할당 실패.
Result<Vec3d> FoliageGroundNormal(const FoliagePaintType& type, FoliageSurfaceTracer& tracer,
                                  const FoliageSurfaceQuery& query, const FoliageSurfaceHit& hit,
                                  FoliageSurfaceVisitor* visitor = nullptr) noexcept;

// instance의 회전을 맞추기 전의 회전(preAlignRotation)에서 normal(월드)에 다시 맞춘다. cell은 칸의
// 월드 변환이다. 맞출 수 없으면 그대로 둔다.
void AlignFoliageToNormal(const FoliagePlacementRules& rules, const Transform& cell,
                          const Vec3d& normal, FoliageInstance& instance) noexcept;

} // namespace rocks
