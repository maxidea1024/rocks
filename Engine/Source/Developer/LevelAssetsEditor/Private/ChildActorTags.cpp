#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/ChildActorTags.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>

namespace rocks {

namespace child_actor_tags {

constexpr LogCategory LogChildActorTags{"LevelAssets"};

// node가 ChildActorComponent면 그 자식 클래스다(아니거나 정하지 않았으면 0).
Result<TypeId> ChildClassOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle node) noexcept {
    using Out = Result<TypeId>;
    auto type = registry.AcquireType(access, node);
    if (!type) {
        return Out::Failure(type.Error());
    }

    auto mounts = registry.Types().IsA(type.Value().Id(), GeneratedType<ChildActorComponent>::Id());
    if (!mounts) {
        return Out::Failure(mounts.Error());
    }

    if (!mounts.Value()) {
        return Out::Success(TypeId{});
    }

    auto borrow = registry.Resolve<ChildActorComponent>(access, node);
    if (!borrow) {
        return Out::Failure(borrow.Error());
    }

    auto component = borrow.Value().Get();
    return component ? Out::Success(component.Value()->ChildActorClass().Id())
                     : Out::Failure(component.Error());
}

// childClass와 그 선언 컴포넌트 가운데 hook을 가진 첫 타입이다(없으면 0).
Result<TypeId> FindTaggedType(const AssetTypeHookTable& table, TypeRegistry& types,
                              TypeId childClass, const Guid& extensionKind) noexcept {
    using Out = Result<TypeId>;
    // 등록되지 않은 클래스는 만들 수 없다. 그 진단은 여기서 내지 않는다.
    auto lease = types.Acquire(childClass);
    if (!lease) {
        return Out::Success(TypeId{});
    }

    const Span<const SubobjectSchema> parts = lease.Value().Schema().subobjects;
    for (usize index = 0; index <= parts.Size(); ++index) {
        const TypeId type = index == 0 ? childClass : parts[index - 1].type;
        auto hook = table.FindNearestExtension(type, extensionKind);
        if (!hook) {
            return Out::Failure(hook.Error());
        }

        if (hook.Value() != nullptr) {
            return Out::Success(type);
        }
    }

    return Out::Success(TypeId{});
}

} // namespace child_actor_tags

Result<void> WarnUntaggedChildActors(Allocator& allocator, const AssetTypeHookTable& table,
                                     ObjectRegistry& registry, const ObjectAccessContext& access,
                                     Span<const ObjectHandle> nodes,
                                     const Guid& extensionKind) noexcept {
    HashSet<TypeId> seen(allocator);
    for (const ObjectHandle node : nodes) {
        auto childClass = child_actor_tags::ChildClassOf(registry, access, node);
        if (!childClass) {
            return Result<void>::Failure(childClass.Error());
        }

        if (childClass.Value() == TypeId{} || seen.Contains(childClass.Value())) {
            continue;
        }

        if (auto added = seen.Add(childClass.Value()); !added) {
            return Result<void>::Failure(added.Error());
        }

        auto tagged = child_actor_tags::FindTaggedType(table, registry.Types(), childClass.Value(),
                                                       extensionKind);
        if (!tagged) {
            return Result<void>::Failure(tagged.Error());
        }

        if (tagged.Value() != TypeId{}) {
            Log::Warning(child_actor_tags::LogChildActorTags,
                         "Child actor class {Class} uses type {Type}, which needs data cooked from "
                         "the objects of a level or prefab; child actors are not saved, so that "
                         "data may be missing in a cooked build",
                         childClass.Value(), tagged.Value());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
