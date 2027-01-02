#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Foliage/Display/FoliageMeshPiece.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>
#include <World/SceneComponent.h>

namespace rocks {

class ObjectRegistry;
class World;
struct ObjectAccessContext;

// 편집하는 식생 타입 에셋이 그리는 것이다(Docs/Design/Foliage 8.9절). 화면과 같은 해석이다. 조명
// 굽기처럼 표시 컴포넌트를 쓰지 않고 저장한 자료에서 메시를 얻는 도구가 쓴다.
//
// 사용 예:
//   StringView reason;
//   auto look = FoliageInstanceLook::Read(registry, access, type, world, reason);
//   if (!look) { /* reason을 알리고 이 타입을 뺀다 */ }
//   for (const FoliageMeshPiece& piece : look.Value().pieces) { ... }
struct ROCKS_FOLIAGE_API FoliageInstanceLook {
    // registry의 type(FoliageType)을 읽는다. world는 충돌 프로필을 답한다. 돌려준 값은 에셋을 닫은
    // 뒤에도 쓴다. 오류(reason에 까닭의 영어 문장이 있다): 메시가 없음 NotFound, 식생 타입이 아님
    // TypeMismatch, 범위를 벗어난 값 InvalidArgument, 할당 실패 OutOfMemory. 스레드: registry와
    // world의 스레드 전용이다.
    static Result<FoliageInstanceLook> Read(ObjectRegistry& registry,
                                            const ObjectAccessContext& access, ObjectHandle type,
                                            const World& world, StringView& reason) noexcept;

    // Actor를 놓는 타입(FoliageTypeActor::PlacesActors)이다. 놓은 Actor가 스스로 보이므로 pieces가
    // 비고 나머지 값은 기본값이다.
    bool placesActors = false;
    // placesActors가 아니면 비어 있지 않다.
    Array<FoliageMeshPiece> pieces{FoliageAllocator()};
    ComponentMobility mobility = ComponentMobility::Static;
    bool castShadow = true;
    bool castStaticShadow = true;
    bool castShadowAsTwoSided = false;
    bool visibleInReflectionCaptures = true;
    // 게임에서 foliage.density_scale에 따라 실제로 줄어드는지다. enableDensityScaling을 켰어도
    // 충돌이나 길찾기에 드는 타입은 줄지 않는다.
    bool followsDensityScale = false;
    // foliage.discard_on_load를 켠 게임이 로드할 때 버리는 타입이다.
    bool discardedOnLoad = false;
};

} // namespace rocks
