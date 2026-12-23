#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class IgnisValidityProvider;
class World;

// 다시 구워야 하는 물체의 수다(Docs/Design/Ignis 12.5·14.16.7절).
struct UnbuiltLighting {
    // 라이트맵을 받아야 하는데 유효한 항목이 없는 메시 컴포넌트 수다.
    usize primitives = 0;
    // 유효한 항목이 없는 Static·Stationary 광원 수다.
    usize lights = 0;

    usize Total() const noexcept {
        return primitives + lights;
    }
};

// 다시 구워야 하는 물체다. 두 배열 모두 컴포넌트 handle이고 World의 Actor 순서다.
struct ROCKS_IGNIS_API UnbuiltLightingObjects {
    UnbuiltLightingObjects() noexcept;

    Array<ObjectHandle> primitives;
    Array<ObjectHandle> lights;
};

// levels(비면 모든 Level)에서 다시 구워야 하는 물체를 out에 모은다. Level 인스턴스의 물체는 주
// Level의 것으로 본다(굽는 결과가 주 Level의 자료에 들어간다). "Lighting Results"의 영향받는 물체
// 목록에 쓴다. World 전체를 한 번에 돌므로 프레임마다 부르지 않는다. 수만 필요하면
// UnbuiltLightingCounter를 쓴다.
//
// 라이트맵을 받는지는 메시의 해상도를 알아야 정해진다. provider가 아직 읽지 않은 메시는 빠지므로
// provider.PendingCount()가 0이고 등록부가 기다리는 자료가 없을 때 부른다. World에 등록부가 없거나
// forceNoPrecomputedLighting이면 비어 있다. provider는 SetLightingValidityProvider로 걸려 있어야
// 한다.
//
// 사용 예:
//   UnbuiltLightingObjects affected;
//   (void)FindUnbuiltLighting(world, provider, Span<const ObjectHandle>(&level, 1), affected);
//   for (const ObjectHandle component : affected.primitives) { /* 줄 하나 */ }
//
// 오류: World 설정을 읽을 수 없으면 그 오류, 할당 실패. 실패하면 out은 비어 있다.
ROCKS_IGNIS_API Result<void> FindUnbuiltLighting(World& world, IgnisValidityProvider& provider,
                                                 Span<const ObjectHandle> levels,
                                                 UnbuiltLightingObjects& out) noexcept;

} // namespace rocks
