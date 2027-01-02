#pragma once

#include <NetReplication/NetPartialReferences.h>
#include "NetPlacedNames.h"
#include "NetTokenTable.h"

#include <Core/Containers/HashSet.h>
#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetObjectOrigin.h>
#include <NetReplication/NetSchemaTable.h>
#include <Object/ObjectAccessContext.h>

namespace rocks::net {

class NetServerReplication;
class NetStateCapture;

// 권한 쪽의 참조 변환이다(Docs/Design/GameNetworking 6.9·6.17절). 필드의 값을 상태로 담을 때 쓰고,
// 모든 연결이 함께 쓰는 토큰의 표를 갖는다. 고치는 것은 게임 스레드만 한다. 상태를 쓰는 쪽은
// NetTokenWriter다.
class NetServerReferences final : public NetPartialReferences {
public:
    NetServerReferences(const NetServerReplication& replication, ObjectRegistry& registry,
                        const ObjectAccessContext& access, const NetSchemaTable& table,
                        NetPlacedDirectory* directory, uint32 indexBits, uint32 maxTokens) noexcept;

    uint32 TokenCount() const noexcept {
        return tokens_.Count();
    }

    const NetPlacedNames& PlacedNames() const noexcept {
        return placed_;
    }

    uint32 IndexBits() const noexcept {
        return indexBits_;
    }

    // 이 토큰의 번호다. 표에 더하지 않는다. 0이면 담을 때 표가 찼거나 메모리가 없었다. 여러 작업이
    // 함께 부른다.
    uint32 NumberOf(const NetToken& token) const noexcept {
        return tokens_.Find(token);
    }

    // 객체의 출처에 번호를 준다. 객체를 등록할 때 부른다.
    void NoteOrigin(const NetObjectOrigin& origin) noexcept;

    // 담지 않고 견주기만 하는 동안에는 번호를 주지도 세지도 않는다(net.debug.verify_dirty).
    void SetChecking(bool isChecking) noexcept {
        isChecking_ = isChecking;
    }

    // 값을 담는 동안의 것을 여기에 센다. null이면 세지 않는다.
    void SetStats(NetStatBlock* stats) noexcept {
        stats_ = stats;
    }

    // 레벨에 저장된 이름으로 가리킬 수 있는 객체인지다. 이름표에 넣지 않는다. 오류: OutOfMemory.
    Result<bool> IsPlaced(ObjectHandle object) const noexcept;

    // 이름표가 차서 이 객체를 가리키지 못한다.
    bool IsPlacedNameRefused(ObjectHandle object) const noexcept;

    // 저장된 객체가 생기거나 없어졌으면, 그것을 가리키는 필드를 capture에 표시한다. 값을 담기 전에
    // 부른다. 바뀐 것이 없으면 바로 끝난다.
    void RefreshPlaced(NetStateCapture& capture) noexcept;

    // 이름표가 지금 판의 답이다. 거짓이면 메모리가 없어 표시하지 못한 필드가 남았다.
    bool IsPlacedCurrent() const noexcept {
        return directory_ == nullptr || directory_->Revision() == placedRevision_;
    }

    // 바뀌었다는 말 없이 답이 달라진 항목의 수다(net.debug.verify_dirty). 항목마다 한 번 알린다.
    uint32 VerifyPlaced() noexcept;

    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;
    NetObjectReference FindNoted(ObjectHandle object) const noexcept override;
    bool IsNotedName(Name name) const noexcept override;
    bool IsNotedAsset(AssetId asset) const noexcept override;
    bool IsNotedClass(TypeId type) const noexcept override;
    bool HasObject(const NetObjectReference& reference) noexcept override;
    void NoteAsset(AssetId asset) noexcept override;
    void NoteClass(TypeId type) noexcept override;
    Result<void> CheckName(Name name) noexcept override;

private:
    static constexpr uint64 NoRevision = NumericLimits<uint64>::Max();

    // 번호를 준다. 표가 찼거나 메모리가 없으면 세고, 그 값은 내용으로 나간다.
    void Note(const NetToken& token) noexcept;
    // 저장된 이름으로 가리킨다. 가리킬 수 없으면 null이다. 오류: OutOfMemory.
    Result<NetObjectReference> FindPlaced(ObjectHandle object) noexcept;
    // 복제하지 않는 타입의 객체면 타입마다 한 번 알린다.
    void WarnUnreplicated(ObjectHandle object) noexcept;

    const NetServerReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    const NetSchemaTable* table_;
    NetTokenTable tokens_;
    bool isChecking_ = false;
    NetStatBlock* stats_ = nullptr;
    HashSet<TypeId> warned_;
    NetPlacedDirectory* directory_;
    NetPlacedNames placed_;
    // 이름표의 모든 항목이 이 판의 답이다.
    uint64 placedRevision_ = NoRevision;
    bool placedFull_ = false;
    uint32 indexBits_;
};

} // namespace rocks::net
