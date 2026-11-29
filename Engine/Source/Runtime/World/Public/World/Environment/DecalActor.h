#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Environment/DecalComponent.h>
#include <World/Actor.h>

namespace rocks {

// decal Actor다(UE ADecalActor — Docs/Design/EngineRuntime 27.4절). root는 DecalComponent이고 상대
// 회전은 pitch −90°(아래)다. 이름은 컴포넌트와 구별하려고 Actor를 붙였다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API DecalActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // 새 root의 기본 pitch(도, UE DecalActor.cpp:30)다.
    static constexpr double DefaultPitchDegrees = -90.0;

    explicit DecalActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 선언 root DecalComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle DecalComponentHandle() const noexcept {
        return decal.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<DecalComponent> decal;
};

} // namespace rocks
