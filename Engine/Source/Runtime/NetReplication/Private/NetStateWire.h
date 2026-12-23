#pragma once

#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetSchema.h>

// State frame의 문법이다(Docs/Design/GameNetworking 7.9절). 쓰는 쪽과 읽는 쪽이 함께 쓴다.
//
//   State  := header record* (End 또는 frame 끝)
//   record := kind(3) index body
namespace rocks::net {

enum class NetRecordKind : uint8 {
    End = 0, // frame 끝을 채우는 0과 같다
    Destroy = 1,
    Create = 2,
    Update = 3,
};

inline constexpr uint32 NetRecordKindBits = 3;

// 한 루트에 딸린 부분(루트 포함)의 상한이다.
inline constexpr uint32 NetMaxObjectParts = 256;

struct NetStateHeader {
    uint8 worldEpoch = 0; // 하위 4 bit만 싣는다
    uint32 revision = 0;
    uint32 serverTick = 0;
    uint32 indexBits = 0;
};

void WriteStateHeader(NetBitWriter& writer, const NetStateHeader& header) noexcept;
// 틀린 값이면 reader가 실패한다.
NetStateHeader ReadStateHeader(NetBitReader& reader) noexcept;

// count개 가운데 켜진 자리를 가장 짧은 방식으로 싣는다: 8개 이하면 bit 그대로, 아니면 전부·번호
// 목록·bit 그대로 가운데 하나. count는 1–256이다.
void WriteFieldMask(NetBitWriter& writer, const NetFieldMask& mask, uint32 count) noexcept;
NetFieldMask ReadFieldMask(NetBitReader& reader, uint32 count) noexcept;

// 레코드 앞뒤의 표식이다(net.debug.record_guards). 쓰기와 읽기가 어긋난 자리를 그 레코드에서
// 잡는다.
class NetRecordGuardWriter {
public:
    NetRecordGuardWriter(NetBitWriter& writer, bool enabled) noexcept;
    void Finish() noexcept;

private:
    NetBitWriter& writer_;
    usize start_;
    bool enabled_;
};

class NetRecordGuardReader {
public:
    NetRecordGuardReader(NetBitReader& reader, bool enabled) noexcept;
    // 길이와 표식이 맞는지다. 틀리면 reader도 실패한다.
    bool Finish() noexcept;

private:
    NetBitReader& reader_;
    usize start_;
    usize length_ = 0;
    bool enabled_;
};

} // namespace rocks::net
