#pragma once

#include "NetPrefabSource.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetClientReplication;

// 클라이언트 World 하나가 서버의 부탁으로 읽은 prefab이다(Docs/Design/GameNetworking 6.59절).
// World가 닫힐 때까지 쥔다. 놓으면 마지막 발사체가 사라질 때 에셋이 내려가고 다음 발사체가 다시
// 기다린다. 읽지 못한 것은 다시 읽지 않는다. 편집기에서 에셋이 새 판으로 바뀌면 둘 다 새로 읽는다.
// 게임 스레드에서만 쓴다.
//
// 사용 예:
//   auto archetype = store.Find(origin.prefab);
//   if (!archetype) { return archetype.Error(); } // NotReady면 다음 수신 단계에 다시 묻는다
//   ...
//   store.Update(replication, nowNs, 5000); // 수신 단계마다
class ROCKS_NETGAME_API NetPrefabStore final : public NetPrefabSource {
public:
    // 서버가 끝없이 다른 에셋을 대도 이만큼만 기억한다.
    static constexpr usize MaxAssets = 4096;

    // world의 PrefabSubsystem이 에셋을 읽어 온다. world는 이것보다 오래 산다.
    explicit NetPrefabStore(World& world) noexcept;
    ~NetPrefabStore();
    NetPrefabStore(const NetPrefabStore&) = delete;
    NetPrefabStore& operator=(const NetPrefabStore&) = delete;

    Result<SharedPtr<const PrefabArchetype>> Find(const Guid& prefab) noexcept override;
    PrefabWorld* Prefabs() const noexcept override;

    // 바뀐 에셋을 새로 읽게 한다. 읽기 시작한 지 warnAfterMs가 지난 것을 에셋마다 한 번 알린다.
    // replication은 그 에셋을 기다리는 객체를 센다. nowNs는 이어지는 시계다.
    void Update(const NetClientReplication& replication, uint64 nowNs, uint32 warnAfterMs) noexcept;

    // 앞에 부른 뒤로 쓸 수 없게 된 에셋의 수다.
    uint32 TakeFailures() noexcept;

    // 읽는 중인 것과 쓸 수 없는 것을 적는다(net.assets). 오류: out의 것.
    Result<void> Describe(const NetClientReplication& replication,
                          StringBuilderBase& out) const noexcept;

    // 시험이 센다.
    usize Count() const noexcept {
        return entries_.Count();
    }

private:
    enum class State : uint8 {
        Idle, // 메모리가 없어 읽기 시작하지 못했다. 물으면 다시 한다
        Loading,
        Loaded, // 원형은 처음 물을 때 만든다
        Failed
    };

    struct Entry {
        State state = State::Idle;
        bool toldSlow = false;
        ErrorCode error = ErrorCode::None;
        // 처음 물은 때다. 0이면 아직 시각을 모른다.
        uint64 requestedNs = 0;
        // 마지막으로 읽은 판이다.
        AssetVersionWatch watch;
        LoadTicket ticket;
        AssetLease lease;
        SharedPtr<const PrefabArchetype> archetype;
    };

    // AssetManager의 늦은 답이 사라진 store를 부르지 않게 한다.
    struct Inbox {
        NetPrefabStore* store = nullptr;
    };

    using Found = Result<SharedPtr<const PrefabArchetype>>;

    AssetManager* Manager() const noexcept;
    Found Request(const Guid& prefab, Entry& entry) noexcept;
    void OnLoaded(Guid prefab, Result<AssetLease> lease) noexcept;
    Found Open(const Guid& prefab, Entry& entry) noexcept;
    // 다시 읽지 않게 하고 알린다. 언제나 NotFound다.
    Found Fail(const Guid& prefab, Entry& entry, ErrorCode error) noexcept;
    // 바뀐 에셋과 묻는 것이 없는 에셋을 잊는다.
    void Forget(const NetClientReplication& replication) noexcept;
    // 에셋의 경로다. 아직 모르면 그렇다고 적는다. error는 읽지 못한 까닭이다.
    StringView PathOf(const Guid& prefab, ErrorCode error = ErrorCode::None) const noexcept;

    World& world_;
    SharedPtr<Inbox> inbox_;
    HashMap<Guid, Entry> entries_;
    // 지난 판이다. 거기서 만든 Actor가 쓸 수 있으므로 World가 닫힐 때까지 쥔다.
    Array<AssetLease> replaced_;
    uint64 nowNs_ = 0;
    // 아직 결과가 없는 것의 수다.
    uint32 waiting_ = 0;
    uint32 failures_ = 0;
    bool toldFull_ = false;
};

} // namespace rocks::net
