#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetLevelPlace.h>
#include <NetReplication/NetObjectId.h>

// 레벨에 놓인 객체를 묶는 메시지의 문법이다(Docs/Design/GameNetworking 6.51절). 모두 종류(8)와
// 월드(8)로 시작하고 byte 끝을 0으로 채운다.
namespace rocks::net {

// 한 메시지의 크기다. 넘으면 나누어 보낸다.
inline constexpr usize NetMaxLevelMessageBytes = usize{64} << 10;
inline constexpr uint32 NetLevelSerialBits = 32;
inline constexpr uint32 NetLevelItemCountBits = 16;
inline constexpr uint32 NetLevelMemberCountBits = 24;
inline constexpr uint32 NetLevelHashBits = 64;
// 상대가 indexBits를 알기 전에도 가므로 폭이 고정이다.
inline constexpr uint32 NetLevelIndexBits = NetObjectId::IndexBits;
inline constexpr uint32 NetLevelRunBits =
    NetLevelIndexBits + NetLevelMemberCountBits + NetObjectId::GenerationBits;

// 클라이언트가 레벨 하나를 올렸거나 내렸다.
struct NetLevelReportItem {
    uint32 serial = 0;
    bool loaded = false;
    // 아래는 올렸을 때만이다.
    Guid key{};
    uint32 memberCount = 0;
    uint64 rosterHash = 0;
    bool placed = false;
    NetLevelPlace place{};
};

ROCKS_NETREPLICATION_API void WriteLevelHeader(NetBitWriter& writer, uint8 kind,
                                               uint8 worldEpoch) noexcept;

// 종류를 읽은 뒤의 월드 번호다. 위 4 bit가 0이 아니면 reader가 실패한다.
uint8 ReadLevelEpoch(NetBitReader& reader) noexcept;

ROCKS_NETREPLICATION_API void WriteGuid(NetBitWriter& writer, const Guid& value) noexcept;
Guid ReadGuid(NetBitReader& reader) noexcept;

ROCKS_NETREPLICATION_API void WriteLevelReportItem(NetBitWriter& writer,
                                                   const NetLevelReportItem& item) noexcept;
// 빈 key, serial 0, 유한하지 않은 자리면 reader가 실패한다.
NetLevelReportItem ReadLevelReportItem(NetBitReader& reader) noexcept;

ROCKS_NETREPLICATION_API void WriteLevelRuns(NetBitWriter& writer,
                                             Span<const NetLevelRun> runs) noexcept;
// 구성원의 수를 돌려준다. 번호가 1–maxObjects 앞을 벗어나거나 maxMembers보다 많으면 reader가
// 실패한다. 겹친 번호는 보지 않는다. 오류: OutOfMemory.
Result<uint32> ReadLevelRuns(NetBitReader& reader, uint32 maxObjects, uint32 maxMembers,
                             Array<NetLevelRun>& runs) noexcept;

// 끝까지 읽었는지다. 남은 bit는 0이어야 한다.
bool FinishLevelMessage(NetBitReader& reader) noexcept;

} // namespace rocks::net
