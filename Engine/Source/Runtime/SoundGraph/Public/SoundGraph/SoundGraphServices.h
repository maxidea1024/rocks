#pragma once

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
// 스레드: program은 제어 쪽이 쓰고 AudioRT가 읽는다. bits·triggers·blocks는 AudioRT가 쓰고 제어
// 쪽이 읽는다(모두 원자).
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

struct SoundGraphServices {
    SoundGraphWatchCell watches[MaxSoundGraphValueOutputs];
};

} // namespace rocks::soundgraph
