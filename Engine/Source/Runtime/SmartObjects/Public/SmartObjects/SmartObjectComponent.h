#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <SmartObjects/SmartObjectDefinitionParameters.h>
#include <SmartObjects/SmartObjectEvent.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <Tags/Tag.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>
#include <World/WorldTypes.h>

namespace rocks {

class SmartObjectDefinition;
class SmartObjectSubsystem;
struct ComponentAssetReady;

// Actor를 Smart Object로 만든다(UE USmartObjectComponent — Docs/Design/SmartObject 4.9절). 정의를
// 로드하면 World의 SmartObjectSubsystem에 스스로 등록하고, World에서 빠질 때 푼다. 자리는 이
// 컴포넌트의 위치와 방향을 따라 움직인다. 등록한 동안은 정의를 바꿀 수 없다.
//
// 사용 예(벤치 Actor의 생성):
//   auto seat = world.AddComponentDeferred<SmartObjectComponent>(bench);
//   (void)world.With<SmartObjectComponent>(seat.Value(), [&](SmartObjectComponent& value) noexcept
//   {
//       return value.SetDefinitionAsset(benchDefinition);
//   });
//   (void)world.FinishAddingComponent(seat.Value());
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Smart Object", Category = "AI")
class ROCKS_SMARTOBJECTS_API SmartObjectComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectComponent(Allocator& allocator) noexcept;
    ~SmartObjectComponent() noexcept override;

    const SoftObjectRef<SmartObjectDefinition>& DefinitionAsset() const noexcept {
        return definitionAsset_;
    }

    // 정의 에셋을 바꾼다. World에 등록되어 있으면 바로 로드한다. 오류(앞의 것 그대로): Smart
    // Object로 등록한 동안이면 Warning 뒤 Busy, 할당 실패. 로드 실패는 Warning이고 정의 없음과
    // 같다.
    Result<void> SetDefinitionAsset(const SoftObjectRef<SmartObjectDefinition>& asset) noexcept;

    // 정의 에셋의 매개변수 가운데 이 컴포넌트가 바꿀 값이다(7.3절).
    const SmartObjectDefinitionParameters& DefinitionParameters() const noexcept {
        return definitionParameters_;
    }

    // 매개변수 값을 바꾼다. 에셋이 있고 World에 등록되어 있으면 바로 다시 로드한다. 값이 같은
    // 컴포넌트는 실행 사본을 나눠 쓴다. 정의에 없거나 형식이 다른 값은 로드할 때 Warning이고
    // 기본값을 쓴다. SetDefinition으로 둔 정의에는 쓰지 않는다. 오류는 SetDefinitionAsset과 같다.
    //
    // 사용 예(활동 태그만 다른 벤치. tagId는 정의의 그 매개변수 id다):
    //   SmartObjectDefinitionParameters changes(allocator);
    //   changes.values = Move(parametersOfTheBench);
    //   (void)changes.overrides.TryPushBack(tagId);
    //   if (auto set = value.SetDefinitionParameters(changes); !set) { return set; }
    Result<void>
    SetDefinitionParameters(const SmartObjectDefinitionParameters& parameters) noexcept;

    // 코드로 만든 정의를 둔다. 에셋 참조는 비운다. World의 SmartObjectSubsystem::Dictionary()로
    // 만든 사본이어야 한다. World에 등록되어 있으면 바로, 아니면 등록할 때 Smart Object로 등록한다.
    // 등록 실패는 Warning이다. 참조를 비우는 통지를 들은 쪽이 다른 에셋을 고르면 그 에셋을 쓰고
    // definition은 버린다. 오류는 위와 같다.
    Result<void> SetDefinition(SharedPtr<const SmartObjectTemplate> definition) noexcept;

    // 로드했거나 코드가 둔 정의다. 없으면 비었다. 등록한 동안 에셋을 다시 저장하면 다음에 등록할
    // 때 새 판으로 바뀐다.
    const SharedPtr<const SmartObjectTemplate>& Definition() const noexcept {
        return definition_;
    }

    // 자리가 기준으로 삼는 지금의 World transform이다. 부모의 비균일 scale이 만든 shear는 버린다.
    Transform SmartObjectTransform() const noexcept;

    // 레벨의 SmartObjectCollection이 이 객체를 모으는지다(UE bCanBePartOfCollection — 7.4절).
    bool CanBePartOfCollection() const noexcept {
        return canBePartOfCollection_;
    }

    // 켜면 레벨이 언로드된 동안에도 찾고 예약할 수 있다. 레벨을 저장할 때와 등록할 때 읽는다.
    // 오류: Smart Object로 등록한 동안이면 Warning 뒤 Busy.
    Result<void> SetCanBePartOfCollection(bool collected) noexcept;

    // 등록한 객체다. 등록하지 않았으면 빈 값이다.
    SmartObjectHandle SmartObject() const noexcept {
        return object_;
    }

    // 정의의 로드를 기다리는지다. 소유 Actor의 시작도 기다린다.
    bool IsLoadPending() const noexcept;
    bool IsReadyToStart() const noexcept override {
        return !IsLoadPending();
    }

    // 게임 규칙의 까닭으로 켜거나 끈다(SmartObjectSubsystem::SetEnabled). 등록하지 않았으면
    // 거짓이다.
    ROCKS_FUNCTION(ScriptCallable) bool SetSmartObjectEnabled(bool enabled) noexcept;
    // 까닭을 정해 켜거나 끈다. 까닭이 하나라도 꺼져 있으면 객체는 꺼진다.
    ROCKS_FUNCTION(ScriptCallable)
    bool SetSmartObjectEnabledForReason(tags::Tag reason, bool enabled) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool IsSmartObjectEnabled() const noexcept;

    // 이 객체에 일어난 일이다(UE OnSmartObjectEvent). change가 그 일이고 interactor는 그 일을 한
    // 사용자의 Actor고, 사용자 값이 SmartObjectActorUser가 아니면 비었다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Smart Object", Params = "change,interactor")
    Event<const SmartObjectEvent&, WeakObjectRef<Actor>> onSmartObjectEvent;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;
    void OnTransformUpdated() noexcept override;
    // 편집하거나 undo한 정의를 다시 로드한다.
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 등록한 동안에는 정의와 모음에 드는지를 바꿀 수 없다.
    bool CanEditField(const EditQuery& query) const noexcept override;
#endif

private:
    friend class SmartObjectSubsystem;

    // World의 subsystem이다. 없으면 nullptr이다(미리보기 World).
    SmartObjectSubsystem* Subsystem() const noexcept;
    // 정의를 바꿀 수 있는지다. 등록한 동안이면 Warning을 남긴다.
    bool CanChangeDefinition() const noexcept;
    void OnDefinitionAssigned() noexcept;
    void OnParametersAssigned() noexcept;
    // 가진 정의를 버리고 에셋을 로드한다. World에 등록하기 전이면 등록할 때 한다.
    void ReloadDefinition() noexcept;
    void RequestDefinition() noexcept;
    void ReleaseDefinition() noexcept;
    static void OnDefinitionReady(const ComponentAssetReady& ready) noexcept;
    void ApplyLoadedDefinition(const AssetId& asset,
                               SharedPtr<const SmartObjectTemplate> definition) noexcept;
    // 다시 저장된 정의를 넣는다. 등록한 객체와, 게임이 푼 등록은 그대로 둔다.
    void ApplyRefreshedDefinition(const AssetId& asset,
                                  SharedPtr<const SmartObjectTemplate> definition) noexcept;
    // 등록하기 직전에 부른다. 등록한 동안 다시 저장된 정의가 있으면 그것으로 바꾼다.
    void UseNextDefinition() noexcept;
    // 편집 World를 멈춘 뒤에 부른다. 등록한 동안 undo로 바뀌었거나 다시 저장된 정의를 쓴다.
    void UseEditedDefinition() noexcept;
    // 정의가 있으면 subsystem에 등록한다. 실패는 Warning이다.
    void RegisterSmartObject() noexcept;
    // 파괴된 컴포넌트의 객체를 없앤다. 모음에 든 객체도 없앤다. 다시 등록하지 못한다.
    void DestroySmartObject() noexcept;
    // subsystem이 부른다. 듣는 쪽이 이 컴포넌트를 없애도 된다(파괴는 미뤄진다).
    void DeliverEvent(const SmartObjectEvent& event) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDefinitionAssigned", Name = "definitionAsset", Edit,
                   Category = "Smart Object",
                   Help = "Slots and behaviors this actor offers to other actors.")
    SoftObjectRef<SmartObjectDefinition> definitionAsset_;
    ROCKS_SETTER(AssignDefinitionAsset, definitionAsset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnParametersAssigned", Name = "definitionParameters",
                   Edit, Category = "Smart Object",
                   Help = "Values this actor changes in the smart object definition.")
    SmartObjectDefinitionParameters definitionParameters_;
    ROCKS_SETTER(AssignDefinitionParameters, definitionParameters_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "canBePartOfCollection", Edit,
                   Category = "Smart Object",
                   Help = "Lets a Smart Object Collection of the level keep this object while the "
                          "level is unloaded.")
    bool canBePartOfCollection_ = false;
    ROCKS_SETTER(AssignCanBePartOfCollection, canBePartOfCollection_)

    ROCKS_NATIVE() SharedPtr<const SmartObjectTemplate> definition_;
    // 등록한 동안 다시 저장된 정의다. 다음 등록이 쓴다. 없으면 비었다.
    ROCKS_NATIVE() SharedPtr<const SmartObjectTemplate> nextDefinition_;
    // 에셋이나 그 매개변수가 바뀌었고 아직 다시 로드하지 않았다.
    ROCKS_NATIVE() bool definitionEdited_ = false;
    // 매개변수 필드에 값이 들어갔다. SetDefinitionParameters가 본다.
    ROCKS_NATIVE() bool parametersAssigned_ = false;
    // World에 등록하기 시작해서 풀기 시작할 때까지다. IsRegistered는 OnRegister 안에서 거짓이다.
    ROCKS_NATIVE() bool active_ = false;
    // subsystem이 묶고 푼다.
    ROCKS_NATIVE() SmartObjectHandle object_;
};

} // namespace rocks
