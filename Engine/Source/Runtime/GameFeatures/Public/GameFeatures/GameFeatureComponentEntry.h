#pragma once

#include <Meta/Annotations.h>
#include <ModularGameplay/ActorExtensionTypes.h>
#include <Object/ClassRef.h>
#include <World/Actor.h>
#include <World/Component.h>

namespace rocks {

// GameFeatureActionAddComponents의 항목 하나다(UE FGameFeatureComponentEntry —
// Docs/Design/ModularGameplay 5.6절).
ROCKS_STRUCT()
struct GameFeatureComponentEntry {
    ROCKS_GENERATED_BODY()

    // 컴포넌트를 받을 Actor 클래스다(파생 포함). 확장을 받겠다고 알린 Actor에만 붙는다
    // (ActorExtensionReceiver.h). Actor 자신은 안 된다.
    ROCKS_PROPERTY(Edit, Category = "Component") ClassRef<Actor> actorClass;
    // 붙일 컴포넌트 클래스다.
    ROCKS_PROPERTY(Edit, Category = "Component") ClassRef<Component> componentClass;
    // 화면을 그리는 쪽에 붙인다(Standalone·ListenServer·Client).
    ROCKS_PROPERTY(Edit, Category = "Component", DisplayName = "Add on Client")
    bool onClient = true;
    // 권한이 있는 쪽에 붙인다(Standalone·ListenServer·DedicatedServer).
    ROCKS_PROPERTY(Edit, Category = "Component", DisplayName = "Add on Server")
    bool onServer = true;
    // 이미 있는 컴포넌트를 어떻게 보는지다.
    ROCKS_PROPERTY(Edit, Category = "Component")
    ComponentRequestFlags flags = ComponentRequestFlags::None;
};

} // namespace rocks
