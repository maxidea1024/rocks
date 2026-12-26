#pragma once

#include "AbilityTemplateLoad.h"

#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AbilityTemplateSet.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

class IAbilityCueSink;

namespace tags {
class TagDictionary;
} // namespace tags

namespace detail {

struct AbilityWorldState;

// World 하나가 읽은 에셋의 실행 사본 목록이다(Docs/Design/Abilities 3.4절). 약하게만 갖는다. 사본은
// lease, 적용 값, 붙은 효과가 쥔다. 사본을 만들면 에셋은 놓는다. 에셋이 새 판으로 바뀔 수 있는 곳
// (에디터)에서는 사본이 사는 동안 에셋을 쥐고, 다시 저장하면 새 사본을 만든다(3.7절).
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

    // 다시 저장해 templates를 대신하게 된 가장 새 사본이다. templates가 가장 새것이거나 이 목록이
    // 만든 것이 아니면 null이다.
    SharedPtr<const AbilityTemplateSet>
    NewestOf(const AbilityTemplateSet& templates) const noexcept;

    // 사본을 새것으로 바꾼 횟수다. 달라졌으면 옛 사본을 쥔 쪽이 NewestOf를 다시 본다.
    uint64 Replacements() const noexcept {
        return replacements_;
    }

    // 살아 있는 사본이 보낼 연출 신호를 sink에 알린다.
    void PreloadCues(IAbilityCueSink& sink) const noexcept;

    // 다시 저장한 에셋의 새 판을 읽기 시작한다(3.7절). 프레임마다 부른다. 새 사본은 다 읽은 뒤에
    // lease와 Find가 준다. 게임에서는 할 일이 없다.
    void Update() noexcept;

    // World가 끝난다. 읽던 것은 ShuttingDown으로 끝난다. 건 함수는 부르지 않고 놓는다.
    void Close() noexcept;

private:
    // AssetManager의 늦은 답이 사라진 store를 부르지 않게 한다.
    struct Inbox {
        AbilityTemplateStore* store = nullptr;
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : older(allocator) {
        }

        // set이 바꾸기 앞의 사본인지다.
        bool IsOlder(const AbilityTemplateSet& set) const noexcept {
            for (const WeakPtr<const AbilityTemplateSet>& previous : older) {
                if (previous.Lock().Get() == &set) {
                    return true;
                }
            }

            return false;
        }

        // 바꾸기 앞의 사본을 쥔 것이 있는지다.
        bool HasOlder() const noexcept {
            for (const WeakPtr<const AbilityTemplateSet>& set : older) {
                if (!set.IsExpired()) {
                    return true;
                }
            }

            return false;
        }

        bool IsLive() const noexcept {
            return !load.IsExpired() || !templates.IsExpired();
        }

        TypeId type{};
        WeakPtr<AbilityTemplateLoad> load{};
        // 가장 새 사본이다.
        WeakPtr<const AbilityTemplateSet> templates{};

        // --- 새 판으로 바뀔 수 있는 AssetManager에서만 쓴다 ---

        // templates를 만든 에셋이다. 쥐어야 다시 저장한 것을 안다.
        AssetLease lease;
        AssetVersionWatch watch{};
        // 기다리는 새 판의 순번이다. 0이면 없다.
        uint64 nextSerial = 0;
        LoadTicket nextTicket;
        bool nextFailed = false;
        // 바꾸기 앞의 사본들이다. 하나라도 남은 동안 새 사본을 쥔다. 옛 사본만 붙은 효과로 남아도
        // 에셋으로 적용할 수 있어야 한다.
        Array<WeakPtr<const AbilityTemplateSet>> older;
        SharedPtr<const AbilityTemplateSet> kept{};
    };

    Result<void> Request(const SharedPtr<AbilityTemplateLoad>& load) noexcept;
    // 새 판을 요청한다. 기다리던 것이 있으면 버린다.
    void RequestNext(AssetId asset, Entry& entry) noexcept;
    Result<LoadTicket> RequestNextTicket(AssetId asset, const Entry& entry) noexcept;
    void OnNextLoaded(AssetId asset, uint64 serial, Result<AssetLease> lease) noexcept;
    // entry의 사본을 lease로 만든 새것으로 바꾼다. 오류면 entry는 그대로다.
    Result<void> Replace(Entry& entry, AssetLease&& lease) noexcept;
    void FailNext(AssetId asset, Entry& entry, ErrorCode error) noexcept;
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
    uint64 lastSerial_ = 0;
    uint64 replacements_ = 0;
    // 마지막으로 항목을 훑은 때의 AssetManager::CompletedRefreshes다.
    uint64 seenRefreshes_ = 0;
    // 읽는 동안 또 저장했을 수 있어 다음 Update가 훑는다.
    bool recheck_ = false;
    HashMap<AssetId, Entry, SeededHash<AssetId>> entries_;
};

} // namespace detail
} // namespace rocks
