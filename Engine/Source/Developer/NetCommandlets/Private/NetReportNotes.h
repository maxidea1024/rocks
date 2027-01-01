#pragma once

#include "NetReportModel.h"
#include "NetReportWriting.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <NetReplication/NetSchemaNames.h>
#include <NetReplication/NetStateNotes.h>

namespace rocks::net {

// 본문의 frame과 그 쪽지를 짝지어 읽는다(Docs/Design/GameNetworking 7.65절).
class NetReportFrames {
public:
    explicit NetReportFrames(const NetCapturedPacket& packet) noexcept
        : frames_(packet.body), notes_(packet.notes) {
        Advance();
    }

    // 끝이거나 깨졌으면 거짓이다.
    bool Next() noexcept;

    bool HasFailed() const noexcept {
        return frames_.HasFailed();
    }

    // frame 하나와 그것의 쪽지다. 쪽지에서 메시지의 머리는 떼어 message에 둔다.
    NetFrameView frame;
    bool hasNote = false;
    bool isNoteBad = false; // 쪽지가 있으나 이 frame의 것으로 읽을 수 없다
    Span<const uint8> note;
    // 지금까지 지나친, 어느 frame의 시작도 아닌 자리의 쪽지다.
    uint32 strayNotes = 0;
    NetMessageNoteHead message{};
    uint32 fragment = 0;
    uint32 fragmentCount = 1;
    // 쪽지의 자리가 세는 내용이다. 메시지면 이 조각에 든 것이라, 조각 0에서만 자리가 맞는다.
    Span<const uint8> content;
    // 내용 전체의 길이다. 메시지면 나누기 전의 것이다.
    usize contentBits = 0;

    bool IsMessage() const noexcept {
        return frame.kind == NetFrameKind::Message;
    }

private:
    void Advance() noexcept {
        hasPending_ = notes_.Next(pendingOffset_, pending_);
    }

    NetFrameReader frames_;
    NetPacketNoteReader notes_;
    uint32 pendingOffset_ = 0;
    Span<const uint8> pending_;
    bool hasPending_ = false;
};

// 표에 없거나 적지 않은 번호면 "(unknown)"이다.
StringView NetReportTypeName(const NetSchemaNames* names, uint32 schema) noexcept;
// 필드나 RPC의 이름이다. 빈 순번이면 "(empty sequence)"다.
StringView NetReportMemberName(const NetSchemaNames* names, const NetStateNote& item) noexcept;

// 레코드를 루트의 타입으로 모은 것이다. bit는 모두 보낸 것이다.
struct NetReportType {
    StringView name{};
    uint64 records = 0;
    uint64 creates = 0;
    uint64 destroys = 0;
    uint64 bits = 0; // 처음 나간 것
    // 온전히 본 레코드의 것이다. 셋을 더하면 그 레코드들의 길이다.
    uint64 fieldBits = 0;
    uint64 rpcBits = 0;
    uint64 headBits = 0;
    uint64 resentBits = 0;

    // 조각 0이 캡처에서 밀려난 메시지의 것만 있으면 수를 몰라 평균이 없다.
    OptionalNumber BitsEach() const noexcept {
        return records == 0
                   ? OptionalNumber{}
                   : OptionalNumber{true, static_cast<double>(fieldBits + rpcBits + headBits) /
                                              static_cast<double>(records)};
    }
};

// 필드나 RPC 하나다.
struct NetReportMember {
    StringView type{}; // 그것이 든 부분의 타입
    StringView name{};
    bool isRpc = false;
    uint64 count = 0;
    uint64 bits = 0;

    OptionalNumber BitsEach() const noexcept {
        return count == 0
                   ? OptionalNumber{}
                   : OptionalNumber{true, static_cast<double>(bits) / static_cast<double>(count)};
    }
};

struct NetReportNoteTotals {
    uint64 sentPackets = 0;
    uint64 notedPackets = 0;
    uint64 cutPackets = 0;
    uint64 guardedPackets = 0;  // 받은 것도 센다
    uint64 unreadableNotes = 0; // 쪽지 하나가 frame 하나의 것이다
    uint64 unreadableNames = 0; // 풀지 못한 이름 표의 수
    // State와 Rpc frame, Message frame의 byte와 그 가운데 쪽지가 설명하는 것이다.
    uint64 stateBytes = 0;
    uint64 explainedStateBytes = 0;
    uint64 messageBytes = 0;
    uint64 explainedMessageBytes = 0;
    uint64 resentMessageBytes = 0;
    // 쪽지가 있는 연결의 수와, 연결마다 쪽지가 있는 첫 패킷부터 마지막 패킷까지를 더한 것이다.
    uint64 connections = 0;
    double connectionSeconds = 0.0;
};

// 쪽지를 이름으로 모은 것이다(7.67절). 이름은 캡처 파일이나 JSON 문서의 글을 빌린다.
class NetReportNotes {
public:
    NetReportNotes() noexcept;

    // 오류: OutOfMemory.
    Result<void> TryCollect(const NetReportModel& model) noexcept;
    // Write가 쓴 것을 읽는다. 오류: 꼴이 다르면 CorruptData, OutOfMemory.
    Result<void> TryRead(JsonValue notes) noexcept;
    // bit가 많은 것부터다.
    void Sort() noexcept;
    void Write(JsonWriter& json) const noexcept;

    const NetReportType* FindType(StringView name) const noexcept;
    const NetReportMember* FindMember(const NetReportMember& like) const noexcept;

    NetReportNoteTotals totals;
    Array<NetReportType> types;
    Array<NetReportMember> members;

private:
    struct MemberKey {
        StringView type;
        StringView name;
        bool isRpc = false;

        friend bool operator==(const MemberKey& left, const MemberKey& right) noexcept {
            return left.isRpc == right.isRpc && left.type == right.type && left.name == right.name;
        }
    };

    struct MemberHash {
        uint64 operator()(const MemberKey& key) const noexcept {
            const Hash<StringView> hash;
            return HashCombine(HashCombine(hash(key.type), hash(key.name)), key.isRpc ? 1 : 0);
        }
    };

    struct FragmentKey {
        uint32 connection = 0;
        uint32 sequence = 0;
        uint32 fragment = 0;

        friend bool operator==(const FragmentKey&, const FragmentKey&) noexcept = default;
    };

    struct FragmentHash {
        uint64 operator()(const FragmentKey& key) const noexcept {
            return HashCombine(MixHash(uint64{key.connection} << 32 | key.sequence), key.fragment);
        }
    };

    struct Period {
        uint64 firstNs = 0;
        uint64 lastNs = 0;
    };

    void AddPacket(const NetReportModel& model, const NetCapturedPacket& packet) noexcept;
    void AddFrame(const NetSchemaNames* names, uint32 connection,
                  const NetReportFrames& frames) noexcept;
    void AddItems(const NetSchemaNames* names, const NetReportFrames& frames) noexcept;
    void NoteTime(const NetCapturedPacket& packet) noexcept;
    // 메모리가 없으면 null이다.
    NetReportType* TypeRow(StringView name) noexcept;
    NetReportMember* MemberRow(StringView type, StringView name, bool isRpc) noexcept;

    HashMap<StringView, uint32> typeRows_;
    HashMap<MemberKey, uint32, MemberHash> memberRows_;
    HashSet<FragmentKey, FragmentHash> seen_;
    Array<Period> periods_;
    HashMap<uint32, uint32> periodRows_;
    bool isOutOfMemory_ = false;
};

// 쪽지의 표를 쓴다. 글은 top줄까지, CSV는 모두다.
void WriteNoteTables(const NetReportNotes& notes, uint32 top, TextReport& report) noexcept;
void WriteNoteCsv(const NetReportNotes& notes, TextReport& report) noexcept;

} // namespace rocks::net
