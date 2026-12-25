#pragma once

#include <Abilities/AbilitySystemComponent.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks::abilities_fixture {

// 게임이 만드는, World와 함께 저장하는 능력 컴포넌트를 선언한 Actor다. 깨어날 때 TestVitalsSet을
// 붙인다(Docs/Design/Abilities 10.3절).
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestHeroActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // Actor가 깨어날 때 부른다. 컴포넌트는 등록되었고 아직 깨어나지 않았다.
    using AwakeHook = void (*)(World& world, ObjectHandle abilities, void* user) noexcept;

    explicit TestHeroActor(Allocator& allocator) noexcept;
    ~TestHeroActor() noexcept;

    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    Result<void> OnAwake() noexcept override;

    // null이면 부르지 않는다. 시험이 끝나기 전에 비운다.
    static void SetAwakeHook(AwakeHook hook, void* user) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> body;
    ROCKS_PROPERTY(Subobject) ObjectRef<AbilitySystemComponent> abilities;
};

} // namespace rocks::abilities_fixture
