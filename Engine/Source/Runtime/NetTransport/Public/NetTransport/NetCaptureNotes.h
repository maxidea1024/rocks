#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>

namespace rocks::net {

// 보낸 패킷 하나의 주석이다(Docs/Design/GameNetworking 7.65절). frame마다 그 안의 어디에 무엇을
// 썼는지를 적은 쪽지 한 덩이가 붙는다. 이 계층은 쪽지의 뜻을 모른다: 적고 읽는 것은 frame을 쓴
// 계층이다. Message frame의 쪽지만 NetMessageNoteHead로 시작한다.
//
// 형식: frame이 놓인 차례로 {frame의 자리 u16, 길이 u16, 내용}이고 수는 little-endian이다.
//
// 사용 예:
//   if (packet.EndFrame() && packet.WantsNote()) { packet.AddNote(MakeNote()); }
//
// 모두 남거나 모두 버린다. 일부만 남으면 적지 못한 bit가 다른 것으로 읽힌다.
class ROCKS_NETTRANSPORT_API NetPacketNotes {
public:
    NetPacketNotes() noexcept;

    // 다음 패킷에 쓴다. 메모리는 놓지 않는다.
    void Clear() noexcept;

    // 본문의 frameOffset에서 시작하는 frame의 쪽지다. 나눠 받은 것을 이어 붙인다. 메모리가 없거나
    // 형식에 들어가지 않으면 Cut과 같다.
    void Add(usize frameOffset, Span<const uint8> first, Span<const uint8> second = {},
             Span<const uint8> third = {}) noexcept;

    // 이 패킷의 주석을 버린다. 다음 Clear까지 더 적지 않는다.
    void Cut() noexcept;

    bool IsCut() const noexcept {
        return isCut_;
    }

    Span<const uint8> View() const noexcept {
        return bytes_.View();
    }

private:
    Array<uint8> bytes_;
    bool isCut_ = false;
};

// 패킷의 주석에서 frame마다의 쪽지를 차례로 꺼낸다. 믿을 수 없는 파일의 것도 읽는다.
//
// 사용 예:
//   NetPacketNoteReader notes(packet.notes);
//   uint32 offset = 0;
//   Span<const uint8> note;
//   while (notes.Next(offset, note)) { Show(offset, note); }
class ROCKS_NETTRANSPORT_API NetPacketNoteReader {
public:
    explicit NetPacketNoteReader(Span<const uint8> notes) noexcept : rest_(notes) {
    }

    // 더 없거나 틀렸으면 거짓이다.
    bool Next(uint32& frameOffset, Span<const uint8>& note) noexcept;

    bool HasFailed() const noexcept {
        return hasFailed_;
    }

private:
    Span<const uint8> rest_;
    uint32 nextOffset_ = 0; // 자리는 늘기만 한다
    bool hasFailed_ = false;
};

// Message frame의 쪽지 앞에 이 계층이 붙이는 것이다. 뒤는 메시지를 보낸 계층의 쪽지다.
struct NetMessageNoteHead {
    static constexpr usize ByteCount = 8;

    uint32 sequence = 0;  // wire의 10 bit가 아니라 메시지의 온 순번
    uint32 byteCount = 0; // 나누기 전 메시지의 크기

    ROCKS_NETTRANSPORT_API void Write(uint8 (&bytes)[ByteCount]) const noexcept;

    // 모자라면 거짓이다. note는 뒤에 남은 것이 된다.
    ROCKS_NETTRANSPORT_API bool Read(Span<const uint8>& note) noexcept;
};

// 쪽지의 번호에 이름과 값 푸는 법을 붙이는 표다(7.66절). 패킷을 보낸 때의 표를 패킷이 가리키고,
// 캡처 파일에는 패킷이 가리키는 표를 모두 쓴다. 내용의 뜻은 쪽지를 적는 계층만 안다.
//
// 번호의 뜻이 바뀌면(World를 바꾸면) 새 객체를 만든다. 가리키는 패킷이 ring에 남는 동안 World보다
// 오래 살므로 아무것도 가리키지 않는 byte로 둔다. 여러 연결이 함께 쥔다.
class NetCaptureNames {
public:
    ROCKS_NETTRANSPORT_API explicit NetCaptureNames(Array<uint8>&& content) noexcept;

    NetCaptureNames(const NetCaptureNames&) = delete;
    NetCaptureNames& operator=(const NetCaptureNames&) = delete;

    Span<const uint8> Content() const noexcept {
        return content_.View();
    }

    // 이 프로세스에서 한 번만 쓰는 번호다. 놓은 표의 자리에 새 표가 생겨도 다르다.
    uint64 Serial() const noexcept {
        return serial_;
    }

private:
    Array<uint8> content_;
    uint64 serial_;
};

} // namespace rocks::net
