#pragma once

#include "NetPartialReferences.h"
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

// 권한 쪽의 참조 변환이다(Docs/Design/GameNetworking 6.9·6.17절). 토큰 표 하나를 모든 연결이 함께
// 쓰고, 연결마다의 차이는 상대가 아는 번호의 bitmap뿐이다. 그 bitmap은 연결이 갖는다.
//
// 사용 예:
//   references.BeginFrame(connection.knownTokens);
//   references.BeginRecord(packet.RemainingItems() - 1);
//   ... schema.WriteSince(...) ...
//   if (kept) { for (uint32 number : references.RecordDefinitions()) { packet.Track(...); } }
//   else { references.RollBackRecord(); }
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

    // known을 쥔 상대에게 가는 frame이나 메시지 하나를 시작한다.
    void BeginFrame(const Array<uint64>& known, NetStatBlock* stats) noexcept;
    // 이 레코드는 새 번호를 maxDefinitions개까지 정의한다. 넘으면 내용만 싣는다.
    void BeginRecord(usize maxDefinitions) noexcept;
    // 레코드를 되돌렸다. 그 안의 정의도 없던 것이 된다.
    void RollBackRecord() noexcept;

    // 이번 레코드가 정의한 번호다. 다음 BeginRecord나 RollBackRecord까지 유효하다.
    Span<const uint32> RecordDefinitions() const noexcept {
        return defined_.View().Slice(recordStart_, defined_.Size() - recordStart_);
    }

    // frame에 실은 정의의 bit 수다.
    usize DefinitionBits() const noexcept {
        return definitionBits_;
    }

    // 상대가 이 번호를 안다. 메모리가 없으면 다음에 다시 정의한다.
    static void MarkKnown(Array<uint64>& known, uint32 number) noexcept;

    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;
    bool HasObject(const NetObjectReference& reference) noexcept override;
    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;
    Result<void> CheckName(Name name) noexcept override;
    void WriteName(NetBitWriter& writer, Name name) noexcept override;
    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override;
    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override;
    // 객체의 출처다(NetOriginWire.h). 비어 있지 않아야 한다.
    void WriteOrigin(NetBitWriter& writer, const NetObjectOrigin& origin) noexcept;

private:
    static constexpr uint64 NoRevision = NumericLimits<uint64>::Max();

    // 저장된 이름으로 가리킨다. 가리킬 수 없으면 null이다. 오류: OutOfMemory.
    Result<NetObjectReference> FindPlaced(ObjectHandle object) noexcept;
    // 복제하지 않는 타입의 객체면 타입마다 한 번 알린다.
    void WarnUnreplicated(ObjectHandle object) noexcept;
    void WriteToken(NetBitWriter& writer, const NetToken& token) noexcept;
    // 이 레코드에서 번호를 정의한다. 자리나 메모리가 없으면 거짓이다.
    bool TryDefine(uint32 number) noexcept;

    const NetServerReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    const NetSchemaTable* table_;
    NetTokenTable tokens_;
    const Array<uint64>* known_ = nullptr;
    NetStatBlock* stats_ = nullptr;
    // 이 frame이 정의한 번호와 그 bitmap이다.
    Array<uint32> defined_;
    Array<uint64> inFrame_;
    usize recordStart_ = 0;
    usize recordLimit_ = 0;
    usize definitionBits_ = 0;
    usize recordStartBits_ = 0;
    HashSet<TypeId> warned_;
    NetPlacedDirectory* directory_;
    NetPlacedNames placed_;
    // 이름표의 모든 항목이 이 판의 답이다.
    uint64 placedRevision_ = NoRevision;
    bool placedFull_ = false;
    uint32 indexBits_;
};

} // namespace rocks::net
