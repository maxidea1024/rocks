#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <SmartObjects/Testing/SmartObjectTest.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 레벨에 놓아 Smart Object 찾기를 시험하는 Actor다(Docs/Design/SmartObject 8.7절, UE
// ASmartObjectTestingActor). runSmartObjectsInEditor를 켜면 게임을 시작하지 않아도 레벨 에디터에서
// 시험이 돌고 결과가 그 자리에 보인다. Actor나 Smart Object를 옮기거나 필드를 고치면 다시 돈다.
// 돌리는 것은 SmartObjectTestSubsystem이다.
//
// 사용 예:
//   auto actor = world.SpawnActor<SmartObjectTestActor>(SpawnParams::At(transform));
//   auto test = world.Objects().NewObject<SmartObjectQueryTest>(
//       world.Access(), TypeIdOf<SmartObjectQueryTest>(), actor.Value(), "Query");
//   (void)world.With<SmartObjectTestActor>(actor.Value(), [&](SmartObjectTestActor& value) noexcept
//   {
//       value.runInGame = true;
//       return world.Objects().AddReference(world.Access(), actor.Value(), value.tests,
//                                           test.Value().Handle());
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Smart Object Test", Category = "AI")
class ROCKS_SMARTOBJECTS_API SmartObjectTestActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectTestActor(Allocator& allocator) noexcept;
    ~SmartObjectTestActor() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    AssetId RootEditorSprite() const noexcept override;
#endif

    // 비어 있는 칸은 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Smart Object", Help = "Tests to run, in order.")
    ObjectRefArray<SmartObjectTest> tests;
    ROCKS_PROPERTY(Edit, Category = "Smart Object",
                   Help =
                       "Run the tests every frame. Otherwise they run again when this actor or a "
                       "smart object moves, or when a test changes.")
    bool runEveryFrame = false;
    ROCKS_PROPERTY(Edit, Category = "Smart Object",
                   Help = "Register the smart objects of the level while it is being edited, so "
                          "that the tests can find them. Definitions of registered smart objects "
                          "can't be changed until this is off.")
    bool runSmartObjectsInEditor = false;
    ROCKS_PROPERTY(Edit, Category = "Smart Object",
                   Help = "Also run the tests while the game is running.")
    bool runInGame = false;

protected:
    // World의 SmartObjectTestSubsystem에 들고 난다(편집 World에서도 불린다).
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;
};

} // namespace rocks
