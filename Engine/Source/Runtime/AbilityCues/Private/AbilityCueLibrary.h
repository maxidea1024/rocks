#pragma once

#include <AbilityCues/AbilityCueTemplate.h>
#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Tags/TagId.h>

namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

namespace detail {

// World 하나가 쓰는 모든 연출 에셋이다(Docs/Design/Abilities 8.5절). 열면 목록의 에셋을 비동기로
// 읽어 실행 사본을 만들고, 모두 끝나면 태그로 찾는 테이블을 만든다. 사본을 만들면 에셋은 놓는다.
// 에셋이 가리키는 이펙트와 소리(Cue bundle)는 Preload로 미리 읽거나 처음 쓸 때 읽고, 닫을 때까지
// 쥔다.
//
// 사용 예:
//   if (library.IsReady()) {
//       for (usize cue = library.Find(tag); cue != IndexNone; cue = library.ParentOf(cue)) { ... }
//   }
class AbilityCueLibrary {
public:
    explicit AbilityCueLibrary(Allocator& allocator) noexcept;
    ~AbilityCueLibrary();

    AbilityCueLibrary(const AbilityCueLibrary&) = delete;
    AbilityCueLibrary& operator=(const AbilityCueLibrary&) = delete;

    // 읽기 시작한다. 읽지 못한 에셋은 Error를 남기고 뺀다. dictionary와 manager는 이 객체보다 오래
    // 산다. 오류: 이미 다른 manager로 열었으면 AlreadyExists, 목록을 만들지 못함, 할당 실패.
    // 실패하면 닫힌 채다.
    Result<void> Open(const tags::TagDictionary& dictionary, AssetManager& manager) noexcept;

    // 읽던 것을 그만두고 쥔 것을 모두 놓는다. 다시 불러도 된다.
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return static_cast<bool>(inbox_);
    }

    // 에셋을 모두 읽어 태그로 찾을 수 있는지다.
    bool IsReady() const noexcept {
        return IsOpen() && left_ == 0;
    }

    // 연출 에셋이나 그것이 쓰는 이펙트와 소리를 읽는 중인지다. 열기 전에는 거짓이다.
    bool IsLoading() const noexcept {
        return left_ > 0 || loadingAssets_ > 0;
    }

    // tag를 맡은 에셋의 번호다. 없으면 가장 가까운 조상 태그의 것이고, 그것도 없으면 IndexNone이다.
    // IsReady일 때만 부른다.
    usize Find(tags::TagId tag) const noexcept;

    // cue 다음에 낼 조상 태그의 에셋이다. callParent가 꺼졌거나 없으면 IndexNone이다.
    usize ParentOf(usize cue) const noexcept;

    // 쓸 수 없는 에셋이면 null이다. Find와 ParentOf가 준 번호는 늘 쓸 수 있다.
    const SharedPtr<const AbilityCueTemplate>& Cue(usize cue) const noexcept {
        return entries_[cue].cue;
    }

    // Cue가 받는 번호의 수다.
    usize Count() const noexcept {
        return entries_.Size();
    }

    // cue가 쓰는 이펙트와 소리가 메모리에 있는지다. 처음 물으면 읽기 시작한다. 읽지 못하면 Error를
    // 한 번 남기고 참이다. 그 에셋을 쓰는 항목만 빼고 낸다.
    bool PrepareAssets(usize cue) noexcept;

    // tags의 신호로 낼 이펙트와 소리를 읽기 시작한다. 아직 테이블이 없으면 적어 두었다가 만든 뒤에
    // 읽는다. 적지 못하거나 읽기를 시작하지 못하면 Error를 남긴다. 그때는 처음 쓸 때 읽는다.
    void Preload(Span<const tags::TagId> tags) noexcept;

    // PrepareAssets가 읽은 cue의 에셋이다. 언어별 판으로 읽었으면 그 판이다. 오류: 읽지 못했거나
    // bundle에 없으면 NotFound, lease를 더 만들지 못함.
    Result<AssetLease> LoadedAsset(usize cue, AssetId asset) const noexcept;

    // 연 동안만 부른다.
    AssetManager& Manager() const noexcept {
        return *manager_;
    }

private:
    // AssetManager의 늦은 답이 사라진 library를 부르지 않게 한다.
    struct Inbox {
        AbilityCueLibrary* library = nullptr;
    };

    enum class AssetsState : uint8 {
        NotAsked,
        Loading,
        // 읽었거나, 읽을 것이 없거나, 읽지 못했다.
        Settled,
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : lease(allocator) {
        }

        AssetId asset{};
        LoadTicket ticket;
        // 아직 읽지 않았거나 쓸 수 없으면 null이다.
        SharedPtr<const AbilityCueTemplate> cue;
        AssetsState assets = AssetsState::NotAsked;
        PrimaryAssetTicket assetsTicket;
        PrimaryAssetLease lease;
    };

    Result<void> Start(AssetManager& manager) noexcept;
    Result<void> Request(usize index) noexcept;
    void OnLoaded(usize index, Result<AssetLease> lease) noexcept;
    Result<void> Build(Entry& entry, const AssetLease& lease) noexcept;
    void BuildTable() noexcept;

    Result<void> StartAssets(usize cue) noexcept;
    Result<bool> RequestAssets(usize index) noexcept;
    void OnAssetsLoaded(usize index, Result<PrimaryAssetLease> lease) noexcept;

    void PreloadTag(tags::TagId tag) noexcept;
    usize FindNearest(tags::TagId tag) const noexcept;

    Allocator* allocator_;
    const tags::TagDictionary* dictionary_ = nullptr;
    AssetManager* manager_ = nullptr;
    SharedPtr<Inbox> inbox_;
    // AssetId 순이다. 연 뒤에는 늘지 않는다.
    Array<Entry> entries_;
    // 아직 읽는 에셋의 수다.
    usize left_ = 0;
    // 이펙트와 소리를 읽고 있는 에셋의 수다.
    usize loadingAssets_ = 0;
    // 태그 번호에서 entries_의 번호로 간다.
    HashMap<uint32, usize> byTag_;
    // 테이블을 만든 뒤에 미리 읽을 태그다.
    HashSet<uint32> wanted_;
};

} // namespace detail
} // namespace rocks
