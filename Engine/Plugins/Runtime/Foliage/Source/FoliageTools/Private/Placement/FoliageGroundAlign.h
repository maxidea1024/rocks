#pragma once

#include <Core/Math/Quaternion.h>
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

// 위쪽 축을 normal(단위 길이)로 눕히는 회전이다. 법선에 맞춘 식생의 회전은 이것에 맞추기 전의
// 회전을 곱한 것이다(UE FFoliageInstance::AlignToNormal). maxAngle(도)이 0보다 크면 그만큼까지만
// 눕힌다. 거의 수평인 면은 수평으로 본다.
ROCKS_FOLIAGETOOLS_API Quatd FoliageNormalRotation(const Vec3d& normal,
                                                   float maxAngle = 0.0f) noexcept;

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
