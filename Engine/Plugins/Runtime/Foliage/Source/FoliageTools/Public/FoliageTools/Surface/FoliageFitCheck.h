#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashSet.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <FoliageTools/Surface/FoliageFootprint.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <World/SceneComponent.h>

namespace rocks {

class FoliageSurfaceTracer;

// 충돌 검사에 쓰는 식생 한 종류의 모양이다. 모두 메시 공간 cm다.
struct FoliageFitShape {
    FoliageFootprint footprint;
    ComponentBounds bounds;
    // 겹침을 보는 상자의 크기 비율이다(FoliageType::collisionScale).
    Vec3d collisionScale{1.0, 1.0, 1.0};
};

// 놓으려는 자리다.
struct FoliageFitPose {
    // 땅에 닿는 자리(월드 cm)다. zOffset만큼 띄우기 전이다.
    Vec3d ground{};
    Quaternion<float> rotation = Quaternion<float>::Identity();
    Vector3<float> scale{1.0f, 1.0f, 1.0f};
    float zOffset = 0.0f;
    // 법선에 맞춰 기울인 식생인지다.
    bool alignToNormal = false;
    // 이미 놓인 식생을 다시 볼 때 그 자신이다. 액터 식생이면 selfActor도 준다.
    FoliageInstanceKey self;
    ObjectHandle selfActor;
    // 이 볼륨들이 심은 식생은 보지 않는다(FoliageSurfaceQuery::ignoredVolumes).
    const HashSet<FoliageRowKey>* ignoredVolumes = nullptr;
};

// 밑동의 네 귀퉁이 아래에 같은 바닥이 있는지다. 거짓이면 낭떠러지 끝이라 밑동이 허공에 뜬다.
// surface는 ground를 찾은 답이다. 밑동 반지름이 0이면 참이다. 오류: 할당 실패.
ROCKS_FOLIAGETOOLS_API Result<bool> IsFoliageSupported(FoliageSurfaceTracer& tracer,
                                                       const FoliageSurfaceHit& surface,
                                                       const FoliageFitShape& shape,
                                                       const FoliageFitPose& pose) noexcept;

// 띄운 자리에서 메시의 상자가 WorldStatic 물체에 막히지 않는지다. 바닥의 Actor와 닿은 식생과
// 자신과 편집기에서 숨긴 Actor는 보지 않는다. 오류: 할당 실패.
ROCKS_FOLIAGETOOLS_API Result<bool> IsFoliageClear(FoliageSurfaceTracer& tracer,
                                                   const FoliageSurfaceHit& surface,
                                                   const FoliageFitShape& shape,
                                                   const FoliageFitPose& pose) noexcept;

// 둘 다 보는 것이다(UE CheckCollisionWithWorld). collisionWithWorld를 켠 종류를 놓을 때 부른다.
//
// 사용 예:
//   auto fits = DoesFoliageFit(tracer, hit, shape, pose);
//   if (!fits || !fits.Value()) { continue; } // 이 후보는 놓지 않는다
ROCKS_FOLIAGETOOLS_API Result<bool> DoesFoliageFit(FoliageSurfaceTracer& tracer,
                                                   const FoliageSurfaceHit& surface,
                                                   const FoliageFitShape& shape,
                                                   const FoliageFitPose& pose) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
