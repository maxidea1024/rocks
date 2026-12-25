#pragma once

#include "AbilityTemplateLoad.h"

#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Core/Containers/HashMap.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetLease;
class AssetManager;
class IAbilityCueSink;

namespace tags {
class TagDictionary;
} // namespace tags

namespace detail {

struct AbilityWorldState;

// World 하나가 읽은 에셋의 실행 사본 목록이다(Docs/Design/Abilities 3.4절). 약하게만 갖는다. 사본은
// lease, 적용 값, 붙은 효과가 쥔다. 사본을 만들면 에셋은 놓는다.
//
// 사용 예:
//   auto lease = store.Load(burn, TypeIdOf<AbilityEffect>());
//   ... AssetManager::Pump ...
//   if (const SharedPtr<const AbilityTemplateSet> burnTemplates = store.Find(burn,
//   TypeIdOf<AbilityEffect>())) { ... }
class AbilityTemplateStore {
public:
    // world는 이 객체보다 오래 산다. 사본을 만들 때마다 그것이 보낼 연출 신호를 world의 cueSink에
    // 알린다.
    AbilityTemplateStore(const AbilityWorldState& world, Allocator& allocator) noexcept;
    ~AbilityTemplateStore();

    AbilityTemplateStore(const AbilityTemplateStore&) = delete;
    AbilityTemplateStore& operator=(const AbilityTemplateStore&) = delete;

    // dictionary가 null이면 태그를 쓰지 않는 World다. 오류: 할당 실패.
    Result<void> Open(const tags::TagDictionary* dictionary) noexcept;

    // 에셋을 읽어 올 곳을 정한다. 오류: 이미 다른 것이면 AlreadyExists.
    Result<void> BindManager(AssetManager& manager) noexcept;

    // 에셋을 읽어 오는 곳이다. 정하지 않았으면 null이다.
    AssetManager* Manager() const noexcept {
        return manager_;
    }

    // type의 에셋 asset을 읽기 시작한다. type은 AbilityEffect, TagEffectTable,
    // AbilityDefinition, AbilityInputMap 가운데 하나다. 이미 읽는 중이거나 사본이 살아 있으면
    // 그것을 함께 쓴다. 오류: null이면 InvalidArgument, Open 전이거나 닫혔으면 ShuttingDown, 읽어
    // 올 곳이나 태그 사전이 없으면 Unsupported, 다른 타입으로 읽고 있으면 TypeMismatch,
    // AssetManager::RequestAsset의 오류(목록에 없는 에셋이면 NotFound), 할당 실패.
    Result<AbilityTemplateLease> Load(AssetId asset, TypeId type) noexcept;

    // 살아 있는 사본이다. 없거나 다른 타입의 에셋이면 null이다.
    SharedPtr<const AbilityTemplateSet> Find(AssetId asset, TypeId type) const noexcept;

    // 살아 있는 사본이 보낼 연출 신호를 sink에 알린다.
    void PreloadCues(IAbilityCueSink& sink) const noexcept;

    // World가 끝난다. 읽던 것은 ShuttingDown으로 끝난다. 건 함수는 부르지 않고 놓는다.
    void Close() noexcept;

private:
    // AssetManager의 늦은 답이 사라진 store를 부르지 않게 한다.
    struct Inbox {
        AbilityTemplateStore* store = nullptr;
    };

    struct Entry {
        bool IsLive() const noexcept {
            return !load.IsExpired() || !templates.IsExpired();
        }

        TypeId type{};
        WeakPtr<AbilityTemplateLoad> load{};
        WeakPtr<const AbilityTemplateSet> templates{};
    };

    Result<void> Request(const SharedPtr<AbilityTemplateLoad>& load) noexcept;
    void OnLoaded(AbilityTemplateLoad& load, Result<AssetLease> lease) noexcept;
    Result<SharedPtr<const AbilityTemplateSet>> Build(TypeId type,
                                                      const AssetLease& lease) noexcept;
    // 읽기를 끝내고 기다리던 함수를 부른다. 부르는 가운데 World가 끝나면 남은 것은 놓기만 한다.
    // 그래서 store가 사라져도 inbox는 쥔다.
    static void Finish(AbilityTemplateLoad& load, const SharedPtr<Inbox>& inbox) noexcept;

    const AbilityWorldState* world_;
    Allocator* allocator_;
    const tags::TagDictionary* dictionary_ = nullptr;
    AssetManager* manager_ = nullptr;
    SharedPtr<Inbox> inbox_;
    HashMap<AssetId, Entry, SeededHash<AssetId>> entries_;
};

} // namespace detail
} // namespace rocks
