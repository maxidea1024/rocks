#pragma once

#include "NetFieldReports.h"

#include <Object/NetDirtySink.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

namespace rocks::net {

class NetClientReplication;
class NetObjectHost;

// 받는 쪽의 게임 코드가 받은 객체의 복제 필드를 쓰는 것을 찾는다(Docs/Design/GameNetworking 6.45절,
// net.debug.warn_client_write). Registry가 필드의 변경을 알리는 길을 쓰므로 쓴 자리에서 바로
// 알린다.
//
// 사용 예:
//   NetClientWriteGuard guard(replication, registry, access);
//   if (guard.TryAttach()) { guard.Watch(object); }
//   ...
//   {
//       const NetClientWriteGuard::Pause pause(&guard); // 받은 값을 쓰는 동안
//       schema.Dequantize(...);
//   }
//   ...
//   guard.Unwatch(object); // 없애거나 놓기 전에. 모두 끈 뒤에 guard를 없앤다
class NetClientWriteGuard final : public NetDirtySink {
public:
    // owner는 객체의 번호를 물을 때만 쓴다.
    NetClientWriteGuard(const NetClientReplication& owner, const NetObjectHost& host,
                        ObjectRegistry& registry, const ObjectAccessContext& access) noexcept;
    ~NetClientWriteGuard();

    // Registry에 다른 것이 걸려 있으면 그것을 밀어내지 않는다. 걸지 못하면 까닭을 알리고 거짓이다.
    bool TryAttach() noexcept;

    // 게임이 그사이 없앤 객체면 아무 일도 하지 않는다.
    void Watch(ObjectHandle object) noexcept;
    void Unwatch(ObjectHandle object) noexcept;

    // 지난번 뒤로 찾은 쓰기의 수다.
    uint32 TakeCount() noexcept {
        const uint32 count = count_;
        count_ = 0;
        return count;
    }

    // 살아 있는 동안의 쓰기는 우리가 하는 것이다. guard가 null이면 아무 일도 하지 않는다.
    class Pause {
    public:
        explicit Pause(NetClientWriteGuard* guard) noexcept : guard_(guard) {
            if (guard_ != nullptr) {
                ++guard_->paused_;
            }
        }

        ~Pause() {
            if (guard_ != nullptr) {
                --guard_->paused_;
            }
        }

        Pause(const Pause&) = delete;
        Pause& operator=(const Pause&) = delete;

    private:
        NetClientWriteGuard* guard_;
    };

private:
    void OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept override;
    void OnNetObjectReclaimed(ObjectHandle object) noexcept override;
    void OnNetTypeReplaced(ObjectHandle object) noexcept override;

    const NetClientReplication& owner_;
    const NetObjectHost& host_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    NetFieldReports reported_;
    uint32 count_ = 0;
    uint32 paused_ = 0;
    bool watchFailed_ = false; // 이미 알렸다
};

} // namespace rocks::net
