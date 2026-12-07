#pragma once

#include <Platform/Atomics.h>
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

struct SoundGraphServices {
    SoundGraphWatchCell watches[MaxSoundGraphValueOutputs];
    // 로그 링이다(logWrite는 AudioRT, logRead는 제어 쪽이 올린다 — 누계).
    SoundGraphLogRecord logs[SoundGraphLogCapacity];
    uint64 logWrite = 0;
    uint64 logRead = 0;
    uint64 logDropped = 0;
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
