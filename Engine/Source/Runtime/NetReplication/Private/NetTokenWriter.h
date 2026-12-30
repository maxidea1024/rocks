#pragma once

#include "NetPartialReferences.h"
#include "NetTokenTable.h"

#include <Core/Containers/Array.h>
#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetObjectOrigin.h>

namespace rocks::net {

class NetServerReferences;

// 레코드에 참조를 쓴다(Docs/Design/GameNetworking 6.9·7.35절). 번호의 표는 모든 연결이 함께 쓰는
// NetServerReferences의 것이고, 여기에는 frame 하나를 쓰는 동안의 것만 있다. 함께 도는 작업마다
// 하나다. 상대가 아는 번호의 bitmap은 연결이 갖는다.
//
// 사용 예:
//   tokens.BeginFrame(connection.knownTokens, stats);
//   tokens.BeginRecord(packet.RemainingItems() - 1);
//   ... schema.WriteSince(...) ...
//   if (kept) { for (uint32 number : tokens.RecordDefinitions()) { packet.Track(...); } }
//   else { tokens.RollBackRecord(); }
class NetTokenWriter final : public NetPartialReferences {
public:
    // shared는 이것보다 오래 살아야 한다.
    NetTokenWriter(NetServerReferences& shared, NamePool* names) noexcept;

    // 패킷 하나의 정의를 할당 없이 적게 한다. 오류: OutOfMemory.
    Result<void> TryReserve(uint32 maxTokens) noexcept;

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

    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override;
    void WriteName(NetBitWriter& writer, Name name) noexcept override;
    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override;
    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override;
    // 객체의 출처다(NetOriginWire.h). 비어 있지 않아야 한다.
    void WriteOrigin(NetBitWriter& writer, const NetObjectOrigin& origin) noexcept;

private:
    void WriteToken(NetBitWriter& writer, const NetToken& token) noexcept;
    // 이 레코드에서 번호를 정의한다. 자리나 메모리가 없으면 거짓이다.
    bool TryDefine(uint32 number) noexcept;

    NetServerReferences* shared_;
    const Array<uint64>* known_ = nullptr;
    NetStatBlock* stats_ = nullptr;
    // 이 frame이 정의한 번호와 그 bitmap이다.
    Array<uint32> defined_;
    Array<uint64> inFrame_;
    usize recordStart_ = 0;
    usize recordLimit_ = 0;
    usize definitionBits_ = 0;
    usize recordStartBits_ = 0;
};

} // namespace rocks::net
