#pragma once

#include <Audio/AudioMixerTypes.h>
#include <Audio/ControlModulationMath.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <SoundGraph/SoundGraphBeatClocks.h>
#include <SoundGraph/SoundGraphTypes.h>

// 그래프 인스턴스가 그래프 밖(엔진)과 나누는 칸 묶음이다(Docs/Design/AudioSystem 3.57.44절 f7a1b).
// 엔진(제어 쪽)이 만들어 소유하고 SoundNodeEnvironment.services로 인스턴스에 넘긴다. 수명은 그
// 인스턴스(교체로 받은 인스턴스 포함)보다 길어야 한다 — 엔진은 생성기 clip 칸과 함께 놓는다.
//
// 출력 감시 칸: 값 출력 번호마다 하나다. 제어 쪽이 program을 감시할 프로그램으로 켜면(release
// 저장), 그 프로그램의 인스턴스가 RenderBlock 끝에 값(bits — 64비트 원자 하나라 찢어지지 않는다)과
// 블록 수를 쓰고 Trigger 출력은 그 블록 trigger 수를 triggers에 더한다. 다른 프로그램의
// 인스턴스(교체 페이드 중 옛 인스턴스)는 쓰지 않는다. 칸은 출력 번호에 고정이다(그래프 교체는 같은
// 칸을 새 프로그램으로 다시 켠다 — 같은 출력의 감시 여럿이 칸을 나누고 제어 쪽이 각자 trigger
// 기준값을 둔다).
//
// 사용 예(엔진 제어 쪽):
//   AtomicStore<Release>(&cell.program, &program);              // 켜기
//   if (AtomicLoad<Acquire>(&cell.blocks) != 0) {               // 묶음마다
//       bits = AtomicLoad<Acquire>(&cell.bits);
//   }
//
// 로그 링(f7a2 — Debug Log 노드): AudioRT가 TryPushSoundGraphLog로 넣고(가득 차면 버리고
// logDropped를 센다) 제어 쪽이 TryPopSoundGraphLog로 꺼낸다(64칸 SPSC — 무할당·무잠금).
//
// 스레드: program은 제어 쪽이 쓰고 AudioRT가 읽는다. bits·triggers·blocks는 AudioRT가 쓰고 제어
// 쪽이 읽는다(모두 원자). 로그 링은 쓰는 쪽 AudioRT 하나, 읽는 쪽 제어 쪽 하나다.
namespace rocks::soundgraph {

class SoundGraphProgram;

// 값 출력 하나의 감시 칸이다.
struct SoundGraphWatchCell {
    // 이 칸을 쓸 프로그램이다(null이면 꺼짐).
    const SoundGraphProgram* program = nullptr;
    // 마지막 값의 64비트 표현이다(Float·Int는 하위 byte, Bool 0·1, Time double).
    uint64 bits = 0;
    // 누적 trigger 수다(Trigger 출력).
    uint64 triggers = 0;
    // 쓴 블록 수다(0이면 아직 값이 없다).
    uint64 blocks = 0;
};

// 로그 링 칸 수다(재생마다 — 제어 묶음 사이에 넘치면 버린다).
inline constexpr uint32 SoundGraphLogCapacity = 64;

// Debug Log 기록 하나다(f7a2). bits는 Float·Int·Bool 값의 64비트 표현(SoundGraphWatchCell.bits와
// 같다), text는 String 값이다. label·text 주소는 프로그램 상수나 재생 파라미터 보관이 쥔다.
struct SoundGraphLogRecord {
    uint32 node = 0;
    SoundPinType type = SoundPinType::Float;
    uint64 bits = 0;
    const SoundGraphString* label = nullptr;
    const SoundGraphString* text = nullptr;
};

// Send·Receive 채널이다(3.57.44절 f7b — 장치마다 (이름, 형식) 하나, 엔진 소유). Send가 블록 끝
// 값(bits — SoundGraphWatchCell.bits와 같은 표현)을 release로 쓰고 sequence를 올린다(0이면 아직 값
// 없음). Trigger는 triggers에 그 블록 trigger 수를 더한다. 모두 원자다.
struct SoundGraphTransmitChannel {
    uint64 bits = 0;
    uint64 sequence = 0;
    uint64 triggers = 0;
};

// 엔진이 구현하는 채널 표다(3.57.44절 f7b). 인스턴스가 생성 때 주소마다 Acquire하고 소멸 때
// Release한다(둘 다 제어 쪽 — 할당 가능). 같은 (이름, 형식)은 같은 채널이다.
class SoundGraphTransmitter {
public:
    virtual ~SoundGraphTransmitter() noexcept = default;

    // (address, type)의 채널을 잡는다(참조를 센다). 오류: 표 가득 CapacityExceeded, 할당 실패.
    virtual Result<SoundGraphTransmitChannel*> Acquire(StringView address,
                                                       SoundPinType type) noexcept = 0;
    // Acquire로 잡은 채널을 놓는다(마지막이면 표에서 비운다).
    virtual void Release(SoundGraphTransmitChannel* channel) noexcept = 0;
};

// 모듈레이터 칸이다(3.57.44절 f7c — 프로그램 모듈레이터 표 번호마다). valueBits는 정규값 float의
// 비트(제어 쪽이 묶음마다 release로 쓰고 AudioRT가 acquire로 읽는다 — 모듈레이터를 못 잡았으면
// 1), parameter는 그 모듈레이터의 매개변수다(단위 변환 — 인스턴스에 넘긴 뒤 바뀌지 않는다).
struct SoundGraphModulatorCell {
    // 1.0f의 비트다.
    static constexpr uint32 UnitBits = 0x3F800000u;

    uint32 valueBits = UnitBits;
    audio::ControlParameterValues parameter;
};

// 재생 하나의 모듈레이터·매개변수 칸이다(3.57.44절 f7c). 엔진(제어 쪽)이 재생 스냅숏마다 만들고
// 인스턴스가 SharedPtr로 쥔다(교체 페이드 중 옛 인스턴스는 옛 칸을 읽는다). 칸 수는 프로그램 표
// 수와 같다.
struct SoundGraphModulation {
    uint32 modulatorCount = 0;
    SoundGraphModulatorCell modulators[MaxSoundGraphModulators];
    uint32 parameterCount = 0;
    audio::ControlParameterValues parameters[MaxSoundGraphModulationParameters];
};

// 엔진이 구현하는 신호 버스 patch 공급자다(3.57.44절 f7d — 재생마다 하나, 프로그램 신호 버스 칸을
// 그 재생의 버스로 푼다). Read·Write 노드가 생성 때(제어 쪽 createResource) 링을 받고 소멸 때
// 놓는다(둘 다 제어 쪽 — 할당 가능). Read 링은 믹서가 쓰고 노드가 읽으며, Write 링은 반대다.
class SoundGraphSignalPatcher {
public:
    virtual ~SoundGraphSignalPatcher() noexcept = default;

    // busSlot 칸 버스의 channels 채널 링을 잡는다. 오류: 칸 밖 InvalidArgument, 버스·patch 칸 없음
    // CapacityExceeded, 할당 실패.
    virtual Result<audio::AudioSignalPatchRing*> Acquire(uint32 busSlot,
                                                         audio::AudioSignalPatchDirection direction,
                                                         uint32 channels) noexcept = 0;
    // Acquire로 받은 링을 놓는다.
    virtual void Release(audio::AudioSignalPatchRing* ring) noexcept = 0;
};

// Wave Writer 사건 링 칸 수와 prefix 사본 byte 상한이다(3.57.44절 f7f).
inline constexpr uint32 SoundGraphWaveEventCapacity = 16;
inline constexpr uint32 SoundGraphWavePrefixBytes = 64;

enum class SoundGraphWaveEventKind : uint8 {
    // 새 파일을 연다(열린 파일이 있으면 먼저 닫는다).
    Open,
    // 열린 파일을 닫는다.
    Close
};

// Wave Writer 사건이다. frameMark는 이 사건 앞까지 링에 넣은 frame 누계다 — 제어 쪽은 거기까지
// 꺼내 앞 파일에 쓴 뒤 사건을 적용한다. prefix는 Open 때의 Filename Prefix 사본(UTF-8, 잘림 —
// 글자 중간에서 자르지 않는다)이다.
struct SoundGraphWaveEvent {
    SoundGraphWaveEventKind kind = SoundGraphWaveEventKind::Open;
    uint32 prefixBytes = 0;
    uint64 frameMark = 0;
    char prefix[SoundGraphWavePrefixBytes] = {};
};

// Wave Writer 노드 하나의 쓰기 칸이다(3.57.44절 f7f — 엔진 소유, 노드 자원이 생성 때 받는다).
// ring은 AudioRT가 쓰고 제어 쪽이 읽는다(채널 수는 노드 채널). 사건 링은 쓰는 쪽 AudioRT 하나,
// 읽는 쪽 제어 쪽 하나다(eventWrite는 AudioRT, eventRead는 제어 쪽이 올린다 — 누계). framesWritten·
// open은 AudioRT 전용이다(Reset을 넘어 남는다 — 열린 파일을 Reset 뒤에도 닫는다).
struct SoundGraphWaveWriterLink {
    audio::AudioSignalPatchRing* ring = nullptr;
    SoundGraphWaveEvent events[SoundGraphWaveEventCapacity];
    uint64 eventWrite = 0;
    uint64 eventRead = 0;
    uint64 framesWritten = 0;
    bool open = false;
};

// 엔진이 구현하는 Wave Writer 쓰기 칸 공급자다(3.57.44절 f7f — 장치에 하나). 노드 자원이 생성
// 때(제어 쪽 createResource) 칸을 받고 소멸 때 놓는다(둘 다 제어 쪽 — 할당 가능). 놓은 칸은
// 제어 쪽이 남은 표본을 쓰고 파일을 닫은 뒤 지운다.
class SoundGraphWaveWriterHost {
public:
    virtual ~SoundGraphWaveWriterHost() noexcept = default;

    // channels 채널·sampleRate의 쓰기 칸을 잡는다. 오류: 채널 0·8 초과 InvalidArgument, 종료 중
    // ShuttingDown, 할당 실패.
    virtual Result<SoundGraphWaveWriterLink*> Acquire(uint32 channels,
                                                      uint32 sampleRate) noexcept = 0;
    // Acquire로 받은 칸을 놓는다.
    virtual void Release(SoundGraphWaveWriterLink* link) noexcept = 0;
};

// Wave Writer 사건을 넣는다(AudioRT). 가득 차면 거짓이다(노드는 다음 블록에 다시 넣는다).
inline bool TryPushSoundGraphWaveEvent(SoundGraphWaveWriterLink& link,
                                       const SoundGraphWaveEvent& event) noexcept {
    const uint64 write = link.eventWrite;
    const uint64 read = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&link.eventRead);
    if (write - read >= SoundGraphWaveEventCapacity) {
        return false;
    }

    link.events[write % SoundGraphWaveEventCapacity] = event;
    platform::AtomicStore<platform::MemoryOrder::Release>(&link.eventWrite, write + 1);
    return true;
}

// 가장 오래된 Wave Writer 사건을 꺼낸다(제어 쪽). 비었으면 거짓이다.
inline bool TryPopSoundGraphWaveEvent(SoundGraphWaveWriterLink& link,
                                      SoundGraphWaveEvent& out) noexcept {
    const uint64 read = link.eventRead;
    const uint64 write = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&link.eventWrite);
    if (read == write) {
        return false;
    }

    out = link.events[read % SoundGraphWaveEventCapacity];
    platform::AtomicStore<platform::MemoryOrder::Release>(&link.eventRead, read + 1);
    return true;
}

struct SoundGraphServices {
    SoundGraphWatchCell watches[MaxSoundGraphValueOutputs];
    // Send·Receive 채널 표다(없으면 null — 그래프 사이 전송 없음, f7b).
    SharedPtr<SoundGraphTransmitter> transmitter;
    // 모듈레이터 칸이다(없으면 null — 모듈레이터 값 1, f7c). 엔진은 인스턴스를 만들기 전에 넣는다.
    SharedPtr<SoundGraphModulation> modulation;
    // 신호 버스 patch 공급자다(없으면 null — Read 무음·Write 버림, f7d). 엔진은 인스턴스를 만들기
    // 전에 넣는다.
    SharedPtr<SoundGraphSignalPatcher> patcher;
    // 장치 시계 표와 재생 scene이다(없으면 null — BeatClock 노드 출력 0, f7e). 인스턴스가 생성 때
    // 프로그램 시계 이름을 이 scene에서 찾는다.
    SharedPtr<SoundGraphBeatClocks> beatClocks;
    uint32 beatScene = 0;
    uint32 beatSceneEpoch = 0;
    // Wave Writer 쓰기 칸 공급자다(없으면 null — Wave Writer는 아무것도 쓰지 않는다, f7f). 엔진은
    // 인스턴스를 만들기 전에 넣는다.
    SharedPtr<SoundGraphWaveWriterHost> waveWriters;
    // 로그 링이다(logWrite는 AudioRT, logRead는 제어 쪽이 올린다 — 누계).
    SoundGraphLogRecord logs[SoundGraphLogCapacity];
    uint64 logWrite = 0;
    uint64 logRead = 0;
    uint64 logDropped = 0;
    // Get WaveTable From Bank가 버퍼보다 큰 bank를 섞지 못하고 floor entry를 그대로 낸 수(누계 —
    // 3.57.47절 f10e1, AudioRT가 원자로 올린다)다.
    uint64 waveTableUnblended = 0;
};

// 로그 기록을 넣는다(AudioRT). 가득 차면 버리고 logDropped를 올린 뒤 거짓이다.
inline bool TryPushSoundGraphLog(SoundGraphServices& services,
                                 const SoundGraphLogRecord& record) noexcept {
    const uint64 write = services.logWrite;
    const uint64 read = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&services.logRead);
    if (write - read >= SoundGraphLogCapacity) {
        (void)platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&services.logDropped, 1);
        return false;
    }

    services.logs[write % SoundGraphLogCapacity] = record;
    platform::AtomicStore<platform::MemoryOrder::Release>(&services.logWrite, write + 1);
    return true;
}

// 가장 오래된 로그 기록을 꺼낸다(제어 쪽). 비었으면 거짓이다.
inline bool TryPopSoundGraphLog(SoundGraphServices& services, SoundGraphLogRecord& out) noexcept {
    const uint64 read = services.logRead;
    const uint64 write = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&services.logWrite);
    if (read == write) {
        return false;
    }

    out = services.logs[read % SoundGraphLogCapacity];
    platform::AtomicStore<platform::MemoryOrder::Release>(&services.logRead, read + 1);
    return true;
}

} // namespace rocks::soundgraph
