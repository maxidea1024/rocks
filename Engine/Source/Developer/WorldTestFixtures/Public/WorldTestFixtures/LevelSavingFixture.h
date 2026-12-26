#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 저장 알림을 받은 LevelSavingComponent가 할 일이다.
enum class LevelSavingAct : uint8 {
    Count,
    // NotReady로 실패한다.
    Fail,
    // 자기 Actor를 없앤다.
    DestroyOwner,
    // Actor를 하나 만든다.
    Spawn,
    // 자기 Actor에 Component를 하나 더한다.
    AddComponent
};

// 저장 알림을 세는 Component다(Docs/Design/LevelPackage 6.3절 — Component::OnLevelSaving).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API LevelSavingComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelSavingComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    // 알림을 받은 횟수다. 저장된 값은 그 저장의 알림까지 센 것이다.
    ROCKS_PROPERTY() int32 notices = 0;

    ROCKS_NATIVE() LevelSavingAct act = LevelSavingAct::Count;

protected:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> OnLevelSaving() noexcept override;
#endif
};

// LevelSavingComponent를 가진 Actor다.
ROCKS_CLASS()
class LevelSavingActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelSavingActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    ObjectHandle Saving() const noexcept {
        return saving.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject) ObjectRef<LevelSavingComponent> saving;
};

} // namespace rocks::world_fixture
