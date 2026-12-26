#pragma once

#include <Core/Memory/Allocator.h>
#include <InputActions/InputContext.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// GameFeatureActionAddInputContexts의 항목 하나다(Lyra FInputMappingContextAndPriority —
// Docs/Design/ModularGameplay 7.3절).
ROCKS_STRUCT()
struct GameFeatureInputContextEntry {
    ROCKS_GENERATED_BODY()

    explicit GameFeatureInputContextEntry(Allocator& allocator) noexcept : context(allocator) {
    }

    // 넣을 입력 컨텍스트 에셋이다. 기능을 켜기 전에 메모리에 올린다.
    ROCKS_PROPERTY(Edit, Category = "Input", AssetBundles = "Client")
    SoftObjectRef<input::InputContext> context;
    // 클수록 먼저 키를 받는다.
    ROCKS_PROPERTY(Edit, Category = "Input") int32 priority = 0;
    // 사용자 키 설정에도 등록한다. 끄면 키 설정 화면에 나오지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Register with Settings")
    bool registerWithSettings = true;
};

} // namespace rocks
