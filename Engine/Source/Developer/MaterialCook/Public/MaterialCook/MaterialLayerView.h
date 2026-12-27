#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Material/MaterialLayerLinkState.h>
#include <MaterialCompiler/MaterialLayerOverride.h>

namespace rocks {

// 유효 스택의 레이어 하나다(Docs/Design/MaterialEditor 15.8절). value가 번역에 드는 것이고 나머지는
// 편집 화면만 쓴다.
struct MaterialLayerView {
    explicit MaterialLayerView(Allocator& allocator) noexcept : displayName(allocator) {
    }

    material::MaterialLayerOverride value;
    String displayName;
    // 고르는 화면을 지금 함수의 친척으로 줄인다.
    bool restrictsLayer = false;
    bool restrictsBlend = false;
    // 부모와 이어졌는가다. 머티리얼의 레이어는 NotFromParent다.
    MaterialLayerLinkState linkState = MaterialLayerLinkState::NotFromParent;
};

} // namespace rocks
