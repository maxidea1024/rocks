#include "SmartObjectParameterHash.h"
#include "SmartObjectTemplateLoad.h"
#include "SmartObjectsLog.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <ObjectSerialization/PropertyBagIdentical.h>

// 정의 에셋의 실행 사본을 찾거나 만든다(Docs/Design/SmartObject 7.3절).
namespace rocks {

namespace {

// 나누는 실행 사본 하나다.
struct SharedDefinition {
    // 매개변수 값의 해시다. 다르면 값을 비교하지 않는다.
    uint64 parameters = 0;
    WeakPtr<const SmartObjectTemplate> definition;
};

// 같은 정의 에셋을 로드한 컴포넌트들이 나누는 실행 사본들이다(EngineRuntime 33.5절). 매개변수 값이
// 같은 컴포넌트가 하나를 나눈다. 컴포넌트가 쥐므로 아무도 쓰지 않는 사본은 없어진다.
struct SmartObjectTemplateShared final : ComponentAssetShared {
    explicit SmartObjectTemplateShared(Allocator& allocator) noexcept : definitions(allocator) {
    }

    // loader는 나누는 값을 const로 준다. 목록은 게임 스레드에서만 고친다.
    mutable Array<SharedDefinition> definitions;
};

// definitions에서 매개변수 값이 parameters와 같은 사본이다. 없으면 빈 값이다.
Result<SharedPtr<const SmartObjectTemplate>>
FindDefinition(const Array<SharedDefinition>& definitions, ObjectRegistry& assets,
               const PropertyBag& parameters, uint64 hash, Allocator& allocator) noexcept {
    using Output = Result<SharedPtr<const SmartObjectTemplate>>;
    for (const SharedDefinition& entry : definitions) {
        if (entry.parameters != hash) {
            continue;
        }

        SharedPtr<const SmartObjectTemplate> definition = entry.definition.Lock();
        if (!definition) {
            continue;
        }

        const auto same = PropertyBagIdentical(allocator, assets, assets.OwnerAccess(),
                                               definition->Parameters(), parameters);
        if (!same) {
            return Output::Failure(same.Error());
        }

        if (same.Value()) {
            return Output::Success(Move(definition));
        }
    }

    return Output::Success(SharedPtr<const SmartObjectTemplate>());
}

// entry를 이 에셋의 목록에 더하고, 없어진 사본의 칸을 지운다.
Result<void> ShareDefinition(const ComponentAssetReady& ready, SharedDefinition entry) noexcept {
    if (const auto found = ready.loader->FindShared<SmartObjectTemplateShared>(ready)) {
        Array<SharedDefinition>& definitions = found->definitions;
        for (usize index = definitions.Size(); index != 0; --index) {
            if (definitions[index - 1].definition.IsExpired()) {
                (void)definitions.TryRemoveAtSwap(index - 1);
            }
        }

        return definitions.TryPushBack(Move(entry));
    }

    auto shared = SharedPtr<SmartObjectTemplateShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    if (auto pushed = shared.Value()->definitions.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    return ready.loader->AddShared(ready, Move(shared.Value()));
}

// 실행 사본 하나를 찾거나 만드는 동안의 상태다.
class DefinitionRead {
public:
    DefinitionRead(const ComponentAssetReady& ready, const SmartObjectDefinitionParameters& changes,
                   const tags::TagDictionary& dictionary) noexcept
        : ready_(ready), changes_(changes), dictionary_(dictionary) {
    }

    // 에셋 범위 안에서 찾거나 만든다.
    Result<void> Read(ObjectHandle asset) noexcept {
        ObjectRegistry& assets = ready_.manager->Registry();
        auto parameters = MergeSmartObjectParameters(assets, assets.OwnerAccess(), asset, changes_,
                                                     *ready_.allocator);
        if (!parameters) {
            return Result<void>::Failure(parameters.Error());
        }

        FindShared(assets, parameters.Value());
        if (definition_) {
            return Result<void>::Success();
        }

        auto built = BuildSmartObjectTemplate(assets, assets.OwnerAccess(), asset, dictionary_,
                                              *ready_.allocator, &parameters.Value());
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        definition_ = Move(built.Value());
        made_ = true;
        return Result<void>::Success();
    }

    // 새로 만든 것이면 다음 컴포넌트가 쓰게 올린다. 에셋 범위 밖에서 부른다.
    SharedPtr<const SmartObjectTemplate> Take() noexcept {
        if (made_ && shareError_ == ErrorCode::None) {
            if (auto shared = ShareDefinition(ready_, SharedDefinition{hash_, definition_});
                !shared) {
                shareError_ = shared.Error();
            }
        }

        if (shareError_ != ErrorCode::None) {
            Log::Warning(LogSmartObjects, "Smart object definition {Asset} is not shared: {Error}",
                         ready_.asset, ErrorCodeName(shareError_));
        }

        return Move(definition_);
    }

private:
    // 값을 비교하지 못하면 나누지 않고 이 컴포넌트의 것을 만든다.
    void FindShared(ObjectRegistry& assets, const PropertyBag& parameters) noexcept {
        const auto hashed =
            HashSmartObjectParameters(assets, assets.OwnerAccess(), parameters, *ready_.allocator);
        if (!hashed) {
            shareError_ = hashed.Error();
            return;
        }

        hash_ = hashed.Value();
        const auto shared = ready_.loader->FindShared<SmartObjectTemplateShared>(ready_);
        if (!shared) {
            return;
        }

        auto found =
            FindDefinition(shared->definitions, assets, parameters, hash_, *ready_.allocator);
        if (found) {
            definition_ = Move(found.Value());
        } else {
            shareError_ = found.Error();
        }
    }

    const ComponentAssetReady& ready_;
    const SmartObjectDefinitionParameters& changes_;
    const tags::TagDictionary& dictionary_;
    SharedPtr<const SmartObjectTemplate> definition_;
    uint64 hash_ = 0;
    ErrorCode shareError_ = ErrorCode::None;
    bool made_ = false;
};

} // namespace

Result<SharedPtr<const SmartObjectTemplate>>
ReadSharedSmartObjectTemplate(const ComponentAssetReady& ready,
                              const SmartObjectDefinitionParameters& changes,
                              const tags::TagDictionary& dictionary) noexcept {
    using Output = Result<SharedPtr<const SmartObjectTemplate>>;
    DefinitionRead read(ready, changes, dictionary);
    ErrorCode failure = ErrorCode::None;
    const auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        const auto done = read.Read(object);
        failure = done ? ErrorCode::None : done.Error();
    });
    if (!opened) {
        failure = opened.Error();
    }

    return failure == ErrorCode::None ? Output::Success(read.Take()) : Output::Failure(failure);
}

} // namespace rocks
