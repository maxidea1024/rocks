#include "GameplayStateTreeLog.h"
#include "StateTreeTemplateLoad.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/StateTreeCompiler.h>

// 컴포넌트가 가리키는 에셋의 template을 만들어 나눈다(UE는 에셋이 컴파일 결과를 가진다 —
// Docs/Design/StateTree 12.7절).
namespace rocks {

namespace {

// 에셋 하나의 template이다. 서로 다른 tree가 같은 에셋을 불러도 하나를 나눈다.
struct StateTreeTemplateShared final : ComponentAssetShared {
    SharedPtr<const StateTreeTemplate> templ;
};

// shared가 살아 있는 동안만 찾을 수 있으므로 template을 쥔 쪽이 shared를 함께 쥐게 한다.
SharedPtr<const StateTreeTemplate>
TemplateOf(const SharedPtr<const StateTreeTemplateShared>& shared) noexcept {
    return SharedPtr<const StateTreeTemplate>(shared, shared->templ.Get());
}

// object의 template을 찾거나 만든다. 에셋 범위에서 부른다.
Result<SharedPtr<const StateTreeTemplate>> FindOrBuild(const ComponentAssetReady& ready,
                                                       ObjectHandle object) noexcept {
    using Output = Result<SharedPtr<const StateTreeTemplate>>;
    if (auto found = ready.loader->FindObjectShared<StateTreeTemplateShared>(object)) {
        return Output::Success(TemplateOf(found));
    }

    ObjectRegistry& registry = ready.manager->Registry();
    auto built = BuildStateTreeTemplate(registry, registry.OwnerAccess(), object, *ready.allocator);
    if (!built) {
        return Output::Failure(built.Error());
    }

    auto shared = SharedPtr<StateTreeTemplateShared>::TryMake(*ready.allocator);
    if (!shared) {
        return Output::Failure(shared.Error());
    }

    shared.Value()->templ = Move(built.Value());
    if (auto added = ready.loader->AddObjectShared(object, shared.Value()); !added) {
        Log::Warning(LogGameplayStateTree, "State Tree {Asset} template is not shared: {Error}",
                     ready.asset, ErrorCodeName(added.Error()));
    }

    return Output::Success(TemplateOf(shared.Value()));
}

bool Contains(const Array<SharedPtr<const StateTreeTemplate>>& templates,
              ObjectHandle asset) noexcept {
    for (const SharedPtr<const StateTreeTemplate>& item : templates) {
        if (item->Asset() == asset) {
            return true;
        }
    }

    return false;
}

// root와, 거기서 닿는 에셋들을 넓이 우선으로 모은다. 서로 부르는 에셋이 있어도 하나씩이다.
Result<void> Collect(const ComponentAssetReady& ready, ObjectHandle root,
                     Array<SharedPtr<const StateTreeTemplate>>& templates) noexcept {
    auto first = FindOrBuild(ready, root);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (auto pushed = templates.TryPushBack(Move(first.Value())); !pushed) {
        return pushed;
    }

    for (usize index = 0; index < templates.Size(); ++index) {
        // templates가 자라도 template은 제자리다.
        const StateTreeTemplate& caller = *templates[index];
        for (const ObjectHandle asset : caller.LinkedAssets()) {
            if (Contains(templates, asset)) {
                continue;
            }

            auto linked = FindOrBuild(ready, asset);
            if (!linked) {
                Log::Warning(LogGameplayStateTree,
                             "State Tree ({Asset}) can't prepare one of its linked state trees: "
                             "{Error}",
                             caller.AssetName(), ErrorCodeName(linked.Error()));
                continue;
            }

            if (auto pushed = templates.TryPushBack(Move(linked.Value())); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<SharedPtr<const StateTreeTemplateSetShared>>
ReadStateTreeTemplates(const ComponentAssetReady& ready) noexcept {
    using Output = Result<SharedPtr<const StateTreeTemplateSetShared>>;
    if (auto found = ready.loader->FindShared<StateTreeTemplateSetShared>(ready)) {
        return Output::Success(Move(found));
    }

    auto made = SharedPtr<StateTreeTemplateSetShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return Output::Failure(made.Error());
    }

    Result<void> collected = Result<void>::Success();
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        collected = Collect(ready, object, made.Value()->templates);
    });
    if (!opened) {
        return Output::Failure(opened.Error());
    }

    if (!collected) {
        return Output::Failure(collected.Error());
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogGameplayStateTree, "State Tree {Asset} templates are not shared: {Error}",
                     ready.asset, ErrorCodeName(added.Error()));
    }

    return Output::Success(SharedPtr<const StateTreeTemplateSetShared>(Move(made.Value())));
}

} // namespace rocks
