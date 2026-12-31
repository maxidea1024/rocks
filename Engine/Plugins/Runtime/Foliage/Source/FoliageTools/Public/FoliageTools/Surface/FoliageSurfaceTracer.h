#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <FoliageTools/Surface/FoliageNormalSampling.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <FoliageTools/Surface/FoliageSurfaceQuery.h>
#include <FoliageTools/Surface/FoliageSurfaceVisitor.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

class World;

// 식생을 놓을 면을 찾는다(Docs/Design/Foliage 9.5절 — UE AInstancedFoliageActor::FoliageTrace).
// WorldStatic 물체의 삼각형을 보고 가까운 것부터 가린다. 질의 충돌이 없거나 WorldStatic을 막지 않는
// 컴포넌트, 볼륨, 편집기에서 숨긴 Actor, 필터가 받지 않는 면, 물려받을 바닥이 없는 식생은 지나간다.
//
// 컴포넌트를 가린 답을 기억하므로 획 하나나 명령 하나마다 새로 만든다. 오래 쥐면 그사이 숨기거나
// 재질을 바꾼 것을 모른다.
//
// 사용 예:
//   FoliageSurfaceTracer tracer(world);
//   FoliageSurfaceQuery query;
//   query.segment = RandomSegmentInBrush(center, normal, radius, random);
//   query.filter = &filter;
//   auto hit = tracer.Trace(query);
//   if (hit && hit.Value()) { Place(*hit.Value()); }
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageSurfaceTracer {
public:
    explicit FoliageSurfaceTracer(World& world) noexcept;

    FoliageSurfaceTracer(const FoliageSurfaceTracer&) = delete;
    FoliageSurfaceTracer& operator=(const FoliageSurfaceTracer&) = delete;

    World& GetWorld() const noexcept {
        return *world_;
    }

    // 선분에서 처음 맞는 면이다. 없으면 비움이다. visitor가 있으면 위의 규칙을 통과한 면마다
    // 묻는다. 오류: 할당 실패.
    Result<Optional<FoliageSurfaceHit>> Trace(const FoliageSurfaceQuery& query,
                                              FoliageSurfaceVisitor* visitor = nullptr) noexcept;

    // 컴포넌트마다 기억한 답을 버린다. Actor를 숨기거나 보인 뒤에 부른다.
    void ForgetSurfaces() noexcept {
        surfaces_.Clear();
    }

    // component의 종류다. 놓을 수 없는 면이어도 답한다. 오류: 할당 실패.
    Result<FoliageSurfaceKind> KindOf(ObjectHandle component) noexcept;

    // component 위에 놓인 식생을 filter로 다뤄도 되는지다. 충돌이 꺼지거나 숨긴 컴포넌트도 종류만
    // 본다. 오류: 할당 실패.
    Result<bool> Accepts(ObjectHandle component, const FoliageSurfaceFilter& filter) noexcept;

    // 광선 없이 고른 면의 종류, Actor, 바닥을 답한다. 자리와 법선은 부르는 쪽이 채운다. 놓을 수
    // 있는지는 보지 않는다. 채우기가 충돌이 없는 메시의 삼각형에 쓴다. 오류: 할당 실패.
    Result<FoliageSurfaceHit> Describe(const FoliageSurfaceItem& item) noexcept;

    // Trace(query)가 찾은 hit 둘레의 법선을 섞은 단위 법선이다. 같은 자리는 늘 같은 답을 준다.
    // visitor는 hit를 찾을 때 쓴 것이다. 한 컴포넌트만 섞으면 쓰지 않는다.
    // 오류: 할당 실패.
    Result<Vec3d> AverageNormal(const FoliageSurfaceQuery& query, const FoliageSurfaceHit& hit,
                                const FoliageNormalSampling& sampling,
                                FoliageSurfaceVisitor* visitor = nullptr) noexcept;

private:
    // 컴포넌트를 가린 답이다.
    struct Surface {
        FoliageSurfaceKind kind = FoliageSurfaceKind::Other;
        // 필터와 상관없이 놓을 수 없는 면이다.
        bool rejected = false;
        bool translucent = false;
        // 레벨에 저장되어 바닥이 될 수 있는지다.
        bool saved = false;
        Transform worldTransform;
    };

    Result<Surface> SurfaceOf(ObjectHandle component, ObjectHandle actor) noexcept;
    Result<Surface> SurfaceOfBase(ObjectHandle component) noexcept;
    Surface Classify(ObjectHandle component, ObjectHandle actor) noexcept;
    // 닿은 면의 바닥이다. 물려받을 바닥이 없는 식생이면 거짓이다.
    bool FindBase(const Surface& surface, FoliageSurfaceHit& hit) noexcept;

    World* world_;
    Array<HitResult> hits_;
    HashMap<ObjectHandle, Surface> surfaces_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
