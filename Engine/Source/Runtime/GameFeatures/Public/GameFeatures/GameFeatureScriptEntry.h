#pragma once

#include <GameFeatures/Script/GameFeatureScript.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>

namespace rocks {

// GameFeatureActionAddScripts의 항목 하나다(Docs/Design/ModularGameplay 7.4절).
ROCKS_STRUCT()
struct GameFeatureScriptEntry {
    ROCKS_GENERATED_BODY()

    // World마다 만들 Sparks 클래스다. GameFeatureScript 자신은 안 된다.
    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<GameFeatureScript> scriptClass;
    // 화면을 그리는 쪽에 만든다(Standalone·ListenServer·Client).
    ROCKS_PROPERTY(Edit, Category = "Script", DisplayName = "Add on Client") bool onClient = true;
    // 권한이 있는 쪽에 만든다(Standalone·ListenServer·DedicatedServer).
    ROCKS_PROPERTY(Edit, Category = "Script", DisplayName = "Add on Server") bool onServer = true;
};

} // namespace rocks
