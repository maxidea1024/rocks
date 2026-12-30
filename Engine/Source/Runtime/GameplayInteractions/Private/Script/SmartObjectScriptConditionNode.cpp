// Sparks로 답하는 선택 조건이다(Docs/Design/SmartObject 7.2절).
#include "../GameplayInteractionsLog.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <GameplayInteractions/Script/SmartObjectScriptCondition.generated.h>
#include <GameplayInteractions/Script/SmartObjectScriptConditionNode.h>
#include <Object/ObjectRegistry.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagObjectLink.h>
#include <SmartObjects/SmartObjectConditionSchema.h>
#include <SmartObjects/SmartObjectHandle.generated.h>
#include <SmartObjects/SmartObjectSlotHandle.generated.h>
#include <World/Actor.generated.h>
#include <World/ScriptObjectPrepare.h>
#include <World/World.h>
#include <WorldConditions/WorldConditionBuildContext.h>
#include <WorldConditions/WorldConditionContext.h>
#include <WorldConditions/WorldConditionResult.h>
#include <WorldConditions/WorldRuntimeConditionWithState.h>

namespace rocks {

namespace {

constexpr StringView IsMetFunction("ReceiveIsMet");

// 조건을 가진 자리 하나의 상태다. 활성화에 실패해도 남으므로 실패를 한 번만 알린다.
struct ScriptConditionState {
    RootRef<Object> object;
    // 이 revision의 클래스와 이 host로는 객체를 만들지 못한다. 하나라도 바뀌면 다시 해 본다.
    const ScriptObjectHost* failedHost = nullptr;
    uint32 failedRevision = 0;
    bool failed = false;
    // 부르지 못했거나 스크립트가 오류를 돌려준 것을 알렸다. 고쳐지면 지운다.
    bool reported = false;
};

// 만들 때 정해지는 것이다.
struct ScriptConditionSetup {
    explicit ScriptConditionSetup(Allocator& allocator) noexcept : ownerName(allocator) {
    }

    TypeId scriptClass;
    Guid function;
    PropertyBag inputs;
    // 로그에 쓸 정의 에셋의 이름이다.
    String ownerName;
    WorldConditionDataRef user;
    WorldConditionDataRef actor;
    WorldConditionDataRef object;
    WorldConditionDataRef slot;
};

// inputs의 멤버를 모두 object의 필드에 쓴다. 실패하면 failed는 그 멤버의 이름이다.
Result<void> WriteInputs(World& world, const TypeLease& type, ObjectHandle object,
                         const PropertyBag& inputs, StringView& failed) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    for (const PropertyBagPropertyDesc& desc : inputs.Descs()) {
        failed = desc.name.View();
        const auto link = PropertyBagObjectLink::ToObject(registry, access, type, inputs, desc);
        if (!link) {
            return Result<void>::Failure(link.Error());
        }

        if (auto written = link.Value().Write(registry, access, object, inputs); !written) {
            return written;
        }
    }

    failed = StringView();
    return Result<void>::Success();
}

class ScriptConditionRuntime final : public WorldRuntimeConditionWithState<ScriptConditionState> {
public:
    explicit ScriptConditionRuntime(ScriptConditionSetup setup) noexcept : setup_(Move(setup)) {
    }

    bool ActivateWith(WorldConditionContext& context,
                      ScriptConditionState& state) const noexcept override {
        World* const world = context.FindService<World>();
        if (world == nullptr) {
            return false;
        }

        const auto type = world->Objects().Types().Acquire(setup_.scriptClass);
        const uint32 revision = type ? type.Value().Revision() : 0;
        const ScriptObjectHost* const host = world->ScriptObjects();
        if (state.failed && state.failedRevision == revision && state.failedHost == host) {
            return false;
        }

        StringView input;
        const Result<void> created =
            type ? Create(*world, type.Value(), context.FindObject(setup_.actor), state, input)
                 : Result<void>::Failure(type.Error());
        state.failed = !created;
        state.failedRevision = revision;
        state.failedHost = host;
        if (!created) {
            // World가 객체를 만들다 실패했으면 그 까닭은 World가 이미 남겼다. 여기서는 어느 정의의
            // 어느 입력인지 남긴다.
            Log::Error(LogGameplayInteractions,
                       "Smart object definition ({Owner}) could not create its script condition "
                       "({Error}){Input}{Name}",
                       setup_.ownerName.View(), ErrorCodeName(created.Error()),
                       input.IsEmpty() ? StringView() : StringView(" because of the input "),
                       input);
        }

        return created.IsOk();
    }

    WorldConditionResult EvaluateWith(WorldConditionContext& context,
                                      ScriptConditionState& state) const noexcept override {
        World* const world = context.FindService<World>();
        const auto* const object = context.FindStruct<SmartObjectHandle>(setup_.object);
        const auto* const slot = context.FindStruct<SmartObjectSlotHandle>(setup_.slot);
        if (world == nullptr || object == nullptr) {
            return WorldConditionResult::Uncached(false);
        }

        const WeakObjectRef<Actor> user(context.FindObject(setup_.user));
        const SmartObjectHandle smartObject = *object;
        const SmartObjectSlotHandle place = slot != nullptr ? *slot : SmartObjectSlotHandle{};
        // 부르지 못했으면 그 까닭이고, 불렀으면 스크립트의 답이다.
        Result<bool> answer = Result<bool>::Failure(ErrorCode::NotReady);
        const ObjectHandle handle = state.object.Handle();
        const auto borrowed = world->With<SmartObjectScriptCondition>(
            handle, [&](SmartObjectScriptCondition& condition) noexcept {
                auto outcome =
                    GeneratedType<SmartObjectScriptCondition>::RocksScriptCall_ReceiveIsMet(
                        condition, user, smartObject, place);
                answer = outcome.called ? Move(outcome.value.Value())
                                        : Result<bool>::Failure(outcome.reason);
            });
        if (!borrowed) {
            answer = Result<bool>::Failure(borrowed.Error());
        }

        // 답은 지금 필요하다. 기다리기 시작한 것은 이어 갈 곳이 없다. Awake나 Enable이 시작한 것도
        // 같다.
        world->CancelPendingScriptCalls(handle);
        if (!answer && !state.reported) {
            Log::Warning(LogGameplayInteractions,
                         "Script condition of smart object definition ({Owner}) failed ({Error}); "
                         "the condition is false",
                         setup_.ownerName.View(), ErrorCodeName(answer.Error()));
        }

        state.reported = !answer;
        return WorldConditionResult::Uncached(answer && answer.Value());
    }

    void DeactivateWith(WorldConditionContext& context,
                        ScriptConditionState& state) const noexcept override {
        const ObjectHandle object = state.object.Handle();
        if (World* const world = context.FindService<World>(); world != nullptr) {
            world->DestroyScriptObject(object);
        }

        state.object.Reset();
    }

private:
    Result<void> Create(World& world, const TypeLease& type, ObjectHandle outer,
                        ScriptConditionState& state, StringView& failedInput) const noexcept {
        if (type.Kind() != TypeKind::Class || !type.IsA(TypeIdOf<SmartObjectScriptCondition>())) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        struct Prepare {
            const TypeLease& type;
            const PropertyBag& inputs;
            StringView& failed;
        };

        Prepare prepare{type, setup_.inputs, failedInput};
        ScriptObjectPrepare step;
        step.run = [](void* target, World& owner, ObjectHandle object) noexcept {
            Prepare& values = *static_cast<Prepare*>(target);
            return WriteInputs(owner, values.type, object, values.inputs, values.failed);
        };
        step.context = &prepare;
        auto made = world.CreateScriptObject(setup_.scriptClass, outer, step);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const ObjectHandle object = made.Value().Handle();
        const auto overridden = world.With<SmartObjectScriptCondition>(
            object, [&](SmartObjectScriptCondition& condition) noexcept {
                return QueryScriptOverride(condition, setup_.function) ==
                       ScriptOverrideCheck::Overridden;
            });
        if (!overridden || !overridden.Value()) {
            world.DestroyScriptObject(object);
            return Result<void>::Failure(overridden ? ErrorCode::Unsupported : overridden.Error());
        }

        state.object = Move(made.Value());
        return Result<void>::Success();
    }

    ScriptConditionSetup setup_;
};

// 클래스가 기반의 파생이고 inputs가 그 필드와 맞는지다. 맞지 않는 것을 모두 알린다.
Result<void> CheckRegistered(const WorldConditionBuildContext& context, const TypeLease& type,
                             const PropertyBag& inputs) noexcept {
    if (type.Kind() != TypeKind::Class || !type.IsA(TypeIdOf<SmartObjectScriptCondition>())) {
        Log::Error(LogGameplayInteractions,
                   "Smart object definition ({Owner}) has a script condition whose class doesn't "
                   "derive from SmartObjectScriptCondition",
                   context.OwnerName());
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Result<void> checked = Result<void>::Success();
    for (const PropertyBagPropertyDesc& desc : inputs.Descs()) {
        const auto link =
            PropertyBagObjectLink::ToObject(context.Assets(), context.Access(), type, inputs, desc);
        if (!link) {
            Log::Error(LogGameplayInteractions,
                       "Smart object definition ({Owner}) can't connect the input {Name} to the "
                       "field of its script condition: {Error}",
                       context.OwnerName(), desc.name.View(), ErrorCodeName(link.Error()));
            checked = Result<void>::Failure(link.Error());
        }
    }

    return checked;
}

} // namespace

SmartObjectScriptCondition::SmartObjectScriptCondition(Allocator& allocator) noexcept {
    static_cast<void>(allocator);
}

Result<bool> SmartObjectScriptCondition::ReceiveIsMet(WeakObjectRef<Actor>,
                                                      const SmartObjectHandle&,
                                                      const SmartObjectSlotHandle&) noexcept {
    return Result<bool>::Success(false);
}

Result<UniquePtr<WorldRuntimeCondition>> SmartObjectScriptConditionNode::CreateRuntimeCondition(
    WorldConditionBuildContext& context) const noexcept {
    using Made = Result<UniquePtr<WorldRuntimeCondition>>;
    if (scriptClass.IsNull() || scriptClass.Id() == TypeIdOf<SmartObjectScriptCondition>()) {
        Log::Error(LogGameplayInteractions,
                   "Smart object definition ({Owner}) has a script condition without a Sparks "
                   "class derived from SmartObjectScriptCondition",
                   context.OwnerName());
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const auto object = context.RequireData(SmartObjectConditionSchema::SmartObjectHandleName,
                                            TypeIdOf<SmartObjectHandle>());
    if (!object) {
        return Made::Failure(object.Error());
    }

    // 클래스가 아직 없으면 식을 활성화할 때 확인한다.
    if (const auto type = context.Types().Acquire(scriptClass.Id()); type) {
        if (auto checked = CheckRegistered(context, type.Value(), inputs); !checked) {
            return Made::Failure(checked.Error());
        }
    } else if (type.Error() != ErrorCode::NotFound) {
        return Made::Failure(type.Error());
    }

    const auto function =
        context.Types().FindFunctionByName(TypeIdOf<SmartObjectScriptCondition>(), IsMetFunction);
    if (!function) {
        return Made::Failure(function.Error());
    }

    Allocator& allocator = context.ConditionAllocator();
    ScriptConditionSetup setup(allocator);
    if (auto named = setup.ownerName.TryAssign(context.OwnerName()); !named) {
        return Made::Failure(named.Error());
    }

    if (!inputs.IsEmpty()) {
        auto copy = inputs.TryClone(allocator);
        if (!copy) {
            return Made::Failure(copy.Error());
        }

        setup.inputs = Move(copy.Value());
    }

    setup.scriptClass = scriptClass.Id();
    setup.function = function.Value().Schema().id;
    setup.object = object.Value();
    setup.user = context.FindData(SmartObjectConditionSchema::UserActorName, TypeIdOf<Actor>());
    setup.actor =
        context.FindData(SmartObjectConditionSchema::SmartObjectActorName, TypeIdOf<Actor>());
    setup.slot = context.FindData(SmartObjectConditionSchema::SlotHandleName,
                                  TypeIdOf<SmartObjectSlotHandle>());
    return context.MakeCondition<ScriptConditionRuntime>(Move(setup));
}

} // namespace rocks
