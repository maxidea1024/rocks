#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetTransport/NetCaptureNotes.h>
#include <NetTransport/NetConnectionEvents.h>
#include <NetTransport/NetProtocol.h>

// 패킷 캡처를 뜰 수 있는 빌드인지다. 캡처에는 게임 내용의 평문이 들므로 배포용 클라이언트는 켤 수
// 없다. 배포용 전용 서버는 운영자가 켠다.
#if ROCKS_BUILD_RELEASE && ROCKS_WITH_CLIENT_CODE
#define ROCKS_WITH_NET_CAPTURE 0
#else
#define ROCKS_WITH_NET_CAPTURE 1
#endif

namespace rocks::net {

enum class NetCaptureDirection : uint8 {
    Sent = 0,
    Received = 1,
};

// 캡처한 패킷 하나다. body는 봉인하기 전(연 뒤)의 평문 frame 나열이다. 비밀로 표시한 Message
// frame(NetMessageHead)은 머리 뒤가 0으로 지워져 있다.
struct NetCapturedPacket {
    uint64 timeNs = 0;
    uint64 number = 0;
    uint32 tick = 0;
    uint32 connection = 0;
    uint16 datagramBytes = 0;
    NetCaptureDirection direction = NetCaptureDirection::Sent;
    // 상대를 들이기 앞에 받은 것이다. 표시를 믿지 않고 모든 메시지의 내용과, 읽지 못하는 frame부터
    // 그 뒤를 모두 지웠다. 그때의 0은 상대가 보낸 것이 아니다.
    bool isGuarded = false;
    // 주석을 적었으나 자리가 없어 버렸다. 아무것도 쓰지 않은 것과 가른다.
    bool isNotesCut = false;
    Span<const uint8> body;
    Span<const uint8> notes; // NetPacketNotes의 형식. 보낸 것에만 있다
    // 쪽지가 쓰는 이름 표다. ring에서 꺼낸 것에는 names가, 파일에서 읽은 것에는 그 파일 안의 번호가
    // 있다(0은 없음).
    const NetCaptureNames* names = nullptr;
    uint32 namesNumber = 0;
};

// 연결마다 두는 최근 패킷의 ring이다(Docs/Design/GameNetworking 10.10절). wire는 암호화돼 있어 외부
// 도구로 볼 수 없으므로 평문을 여기서 뜬다. 넘치면 오래된 것부터 지운다.
//
// 비밀은 여기에 담는 사본에서 지운다(7.64절). 자동 dump와 연속 캡처가 모두 이 사본을 읽는다. 넘겨준
// 본문은 고치지 않는다.
//
// 처음 Add에서 자리를 잡는다. 할당이 실패하면 캡처만 꺼진다(통신은 계속한다).
class ROCKS_NETTRANSPORT_API NetCaptureRing {
public:
    NetCaptureRing() noexcept;

    // 본문, 주석, 항목 표에 쓸 byte 수의 합이다. 0이거나 너무 작으면 끈다. 이미 뜬 것은 버린다.
    // ROCKS_WITH_NET_CAPTURE가 0이면 늘 꺼져 있다.
    void SetCapacity(usize bytes) noexcept;

    bool IsEnabled() const noexcept {
        return capacity_ != 0;
    }

    // names는 packet.notes가 쓰는 표다. 이것을 가리키는 패킷이 모두 밀려날 때까지 쥔다. 본문과
    // 주석이 함께 들어가지 않으면 주석만 버린다.
    void Add(const NetCapturedPacket& packet,
             const SharedPtr<const NetCaptureNames>& names = nullptr) noexcept;

    uint32 Count() const noexcept {
        return count_;
    }

    // 지금까지 뜬 수다(지운 것까지). 켤 때 0부터 다시 센다.
    uint64 TotalCount() const noexcept {
        return firstEntry_ + count_;
    }

    // index 0이 가장 오래된 것이다. span과 names는 다음 Add까지 유효하다.
    NetCapturedPacket At(uint32 index) const noexcept;

private:
    struct Entry {
        uint64 timeNs = 0;
        uint64 number = 0;
        uint64 begin = 0; // 본문 ring의 누적 위치. 본문 뒤에 주석이 있다
        uint32 tick = 0;
        uint32 connection = 0;
        uint32 names = 0; // names_의 누적 위치
        uint16 bodyBytes = 0;
        uint16 noteBytes = 0;
        uint16 datagramBytes = 0;
        NetCaptureDirection direction = NetCaptureDirection::Sent;
        bool isGuarded = false;
        bool isNotesCut = false;
        bool hasNames = false;
    };

    struct HeldNames {
        SharedPtr<const NetCaptureNames> names;
        uint32 packets = 0;
    };

    bool TryHold(const SharedPtr<const NetCaptureNames>& names, Entry& entry) noexcept;

    void DropOldest() noexcept;

    Array<Entry> entries_;
    Array<uint8> bytes_;
    Array<HeldNames> names_; // 뜬 차례다
    uint32 firstNames_ = 0;  // names_의 누적 위치
    usize capacity_ = 0;
    uint64 firstEntry_ = 0; // entries_의 누적 위치
    uint64 byteBegin_ = 0;
    uint64 byteEnd_ = 0;
    uint32 count_ = 0;
};

// 캡처 파일의 머리다.
struct NetCaptureInfo {
    uint32 protocolVersion = NetProtocolVersion;
    uint32 tickRate = 0;
    StringView buildId;
};

struct NetCaptureConnection {
    uint32 id = 0;
    uint64 startNs = 0;
    NetCloseReason closeReason = NetCloseReason::None;
    // 표시용 주소다. 가릴지는 쓰는 쪽이 정한다.
    StringView address;
};

inline constexpr usize NetCaptureMaxTextBytes = 256;

// 캡처 파일(.rnetcap)을 만든다. 형식은 하나이고 분석(net-report), 기록 재생, wire golden이 함께
// 쓴다. 묶음마다 {종류 u8, 길이 u32, 내용}이고 모든 수는 little-endian이다.
//
// 사용 예:
//   NetCaptureWriter writer;
//   writer.Begin({.tickRate = 60, .buildId = build});
//   writer.AddConnection({.id = 3, .startNs = start, .address = "203.0.113.7:7777"});
//   for (uint32 index = 0; index < ring.Count(); ++index) { writer.AddPacket(ring.At(index)); }
//   auto file = writer.TryFinish();              // 첫 오류가 여기서 나온다
//
// 글은 NetCaptureMaxTextBytes에서 자른다(UTF-8 경계).
class ROCKS_NETTRANSPORT_API NetCaptureWriter {
public:
    NetCaptureWriter() noexcept;

    void Begin(const NetCaptureInfo& info) noexcept;
    void AddConnection(const NetCaptureConnection& connection) noexcept;
    // packet.names가 처음 보는 표이면 먼저 쓴다. 그 표는 TryFinish까지 살아 있어야 한다.
    void AddPacket(const NetCapturedPacket& packet) noexcept;
    void AddEvent(uint32 connection, const NetConnectionEvent& event) noexcept;

    // 지금까지 쓴 크기다.
    usize ByteCount() const noexcept {
        return bytes_.Size();
    }

    // 끝 표식을 붙이고 파일 전체를 돌려준다. 결과는 writer가 사는 동안 유효하다. 오류: OutOfMemory,
    // Overflow.
    Result<Span<const uint8>> TryFinish() noexcept;

private:
    void AddNames(const NetCaptureNames& names, uint32& number) noexcept;

    Array<uint8> bytes_;
    Array<const NetCaptureNames*> names_; // 이미 쓴 표. 번호는 자리 + 1이다
    ErrorCode error_ = ErrorCode::None;
};

// 캡처 파일을 읽을 때 묶음마다 불린다. 부르는 순서는 파일 순서이고 OnBegin이 언제나 처음이다. 글과
// body는 파일 byte를 빌린다.
class NetCaptureVisitor {
public:
    virtual void OnBegin(const NetCaptureInfo&) noexcept {
    }

    virtual void OnConnection(const NetCaptureConnection&) noexcept {
    }

    // 이름 표다. 이것을 가리키는 첫 패킷보다 먼저 온다. 번호는 1부터다.
    virtual void OnNames(uint32, Span<const uint8>) noexcept {
    }

    virtual void OnPacket(const NetCapturedPacket&) noexcept {
    }

    virtual void OnEvent(uint32, const NetConnectionEvent&) noexcept {
    }

protected:
    ~NetCaptureVisitor() = default;
};

// 파일 전체를 읽는다. 잘렸거나 틀린 곳을 만나면 거기서 멈추고 CorruptData다(그 앞의 것은 이미
// 불렸다). 다른 형식 version은 Unsupported다.
ROCKS_NETTRANSPORT_API Result<void> TryReadNetCapture(Span<const uint8> file,
                                                      NetCaptureVisitor& visitor) noexcept;

} // namespace rocks::net
