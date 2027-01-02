#pragma once

#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/ChildActorConfigure.h>
#include <World/ChildActorTemplatePart.h>
#include <World/SceneComponent.h>

namespace rocks {

// Actor 안에 다른 클래스의 Actor를 하나 넣는다(UE UChildActorComponent — Docs/Design/EngineRuntime
// 47장). 전차 위의 포탑처럼 제 수명과 Tick을 가진 부품에 쓴다. 등록이 끝나면 자식을 만들어 루트를
// 여기에 붙이고, 이 컴포넌트나 그 Actor가 없어지면 자식도 같은 이유로 없앤다.
//
// 자식은 저장하지 않고 늘 다시 만든다. 그래서 자식에 직접 쓴 값은 레벨을 다시 열면 남지 않는다.
// 자식을 게임이 직접 없애면 다시 만들지 않는다.
//
// 만들기는 부모의 등록 안에서 돈다. 자식의 OnAwake는 부모를 물을 수 있지만(Actor::ParentActor) 그때
// 부모는 아직 깨지 않았다. 자식의 OnStart는 부모 Actor의 OnStart보다 먼저 온다.
//
// 사용 예:
//   Tank::Tank(Allocator& allocator) noexcept : Actor(allocator) { ... }
//   Result<void> Tank::OnAwake() noexcept {
//       auto mount = GetWorld().AddComponent<ChildActorComponent>(Handle());
//       ...
//       return GetWorld().With<ChildActorComponent>(
//           mount.Value(), [](ChildActorComponent& value) noexcept {
//               return value.SetChildActorClass(ClassRef<Actor>::Of<Turret>());
//           });
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Child Actor", Category = "Gameplay")
class ROCKS_WORLD_API ChildActorComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 자식이 또 자식을 만드는 깊이의 한도다. 만들기가 부모의 등록 안에서 겹쳐 도므로 작게 둔다.
    static constexpr uint32 MaxChildActorDepth = 16;

    explicit ChildActorComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator), childActorCreated(allocator), childActorTemplate_(allocator) {
    }

    ClassRef<Actor> ChildActorClass() const noexcept {
        return childActorClass_;
    }

    // 자식의 클래스를 바꾼다. 등록된 뒤면 옛 자식을 없애고 새로 만든다. 옛 자식에 붙어 있던 다른
    // Actor는 socket 이름과 상대 Transform을 지킨 채 새 자식의 루트로 옮긴다. null이면 자식만
    // 없앤다. 같은 클래스면 아무것도 하지 않는다.
    //
    // 오류: 쓰기 통지 실패, 새 자식을 만들지 못한 오류(CreateChildActor). 만들지 못해도 클래스는
    // 바뀌어 있고 자식은 없다.
    Result<void> SetChildActorClass(ClassRef<Actor> childClass) noexcept;

    // 자식을 만들 때 클래스 기본값 위에 쓰는 값이다(UE ChildActorTemplate). 저장되는 값이라 레벨을
    // 다시 열어도 자식이 같은 모습이다.
    Span<const ChildActorTemplatePart> ChildActorTemplate() const noexcept {
        return childActorTemplate_.View();
    }

    // 템플릿을 바꾼다. 등록된 뒤면 자식을 다시 만든다(붙어 있던 다른 Actor는 SetChildActorClass와
    // 같이 옮긴다). 지금 것과 같으면 아무것도 하지 않는다. 클래스를 바꾸어도 템플릿은 남고, 새
    // 클래스에 없는 값은 쓸 때 빠진다. 값은 World::CaptureChildActorTemplate으로 만든다. 이번
    // 자식에만 줄 값은 템플릿 대신 CreateChildActor의 configure로 넣는다.
    //
    // 오류: World 밖이면 InvalidArgument, 비교와 사본의 할당 실패(템플릿은 그대로다), 쓰기 통지
    // 실패, 새 자식을 만들지 못한 오류(CreateChildActor — 템플릿은 바뀌어 있고 자식은 없다).
    Result<void> SetChildActorTemplate(const Array<ChildActorTemplatePart>& parts) noexcept;

    // 지금의 자식이다. 없거나 없애는 중이면 null handle이다.
    ObjectHandle ChildActor() const noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ChildActor")
    WeakObjectRef<Actor> ScriptChildActor() const noexcept;

    // 자식을 새로 만든다. 이미 있으면 없애고 다시 만든다. 클래스가 없으면 null handle을 돌려준다.
    // 등록할 때 저절로 만들므로, configure로 값을 넣어 다시 만들거나 없앤 자식을 되살릴 때 부른다.
    //
    // 오류(자식은 없는 채다): 등록 전이면 InvalidArgument, 이 컴포넌트나 Actor가 없어지는 중이거나
    // 자식의 hook이 셋 중 하나를 없앴으면 Destroyed, 조상과 같은 클래스거나 MaxChildActorDepth를
    // 넘으면 InvalidArgument(Error 로그), 그 밖은 Spawn의 오류. 클라이언트 World에서 복제하는
    // 클래스면 서버가 보내므로 Unsupported다. 서버에서 받은 자식이 이어져 있을 때도 Unsupported이고
    // 그 자식은 남는다.
    Result<ObjectHandle> CreateChildActor(const ChildActorConfigure& configure = {}) noexcept;

    // 자식을 없앤다. 없으면 아무것도 하지 않는다. 클래스는 그대로다. 오류: World::DestroyActor의
    // 것, 클라이언트 World에서 서버가 보낸 자식이면 Unsupported(서버가 없앤다).
    ROCKS_FUNCTION(ScriptCallable) Result<void> DestroyChildActor() noexcept;

    // 자식의 owner를 이 컴포넌트의 Actor로 둔다(UE bSetOwner). 다음에 만드는 자식부터 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Child Actor", DisplayName = "Set Child Owner",
                   Help = "Makes the owner of this component the owner of the child actor.")
    bool setsChildOwner = false;

    // 자식을 만들어 붙인 뒤 부른다(UE OnChildActorCreated). 자식은 이미 깨어났다.
    ROCKS_PROPERTY(Category = "Child Actor", Params = "childActor")
    Event<WeakObjectRef<Actor>> childActorCreated;

protected:
    bool MakesChildActor() const noexcept final {
        return true;
    }

    void OnVisibilityChanged() noexcept override;
    void ApplyEditEffects(uint16 effects) noexcept override;

private:
    // childActorClass와 childActorTemplate setter의 Apply다(편집, undo, 프리팹 전파가 자식을 다시
    // 만든다).
    void OnChildActorClassAssigned() noexcept;
    Result<bool> HasSameTemplate(Span<const ChildActorTemplatePart> parts) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnChildActorClassAssigned", Name = "childActorClass",
                   Edit, Category = "Child Actor", DisplayName = "Child Actor Class",
                   Help = "Actor class created and attached to this component.")
    ClassRef<Actor> childActorClass_;
    ROCKS_SETTER(AssignChildActorClass, childActorClass_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnChildActorClassAssigned",
                   Name = "childActorTemplate")
    Array<ChildActorTemplatePart> childActorTemplate_;
    ROCKS_SETTER(AssignChildActorTemplate, childActorTemplate_)
};

} // namespace rocks
