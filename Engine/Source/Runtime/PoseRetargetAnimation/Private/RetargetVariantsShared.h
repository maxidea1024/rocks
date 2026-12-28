#pragma once

#include <Core/Memory/Allocator.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetVariants.h>

namespace rocks {

class ObjectRegistry;

namespace detail {

// 같은 리타깃 에셋을 준 컴포넌트들이 나누는 실행 사본들이다(Docs/Design/PoseRetarget 5.3절). 사본이
// 같아야 노드들도 메시와의 연결을 나눈다. 에셋을 쥔 컴포넌트가 있는 동안만 찾는다.
struct RetargetVariantsShared final : ComponentAssetShared {
    RetargetVariantsShared(ObjectRegistry& assets, ObjectHandle retarget,
                           Allocator& allocator) noexcept
        : variants(assets, retarget, allocator) {
    }

    // loader는 나누는 값을 const로 준다. 게임 스레드에서만 찾는다.
    mutable RetargetVariants variants;
};

} // namespace detail
} // namespace rocks
