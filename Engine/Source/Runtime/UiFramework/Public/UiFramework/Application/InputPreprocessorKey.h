#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 입력 전처리기 구간이다(Docs/Design/UiToolkit 48.4절 — UE EInputPreProcessorType). 앞 구간이
// 먼저 본다. 모든 입력을 다른 처리기보다 먼저 봐야 하는 관찰은 Overlay, 엔진·에디터 도구는
// Engine·Editor, 게임 처리기는 Game(기본)이다. Pre* 구간은 바로 뒤 구간보다 먼저 보려는 처리기의
// 자리다.
enum class InputPreprocessorStage : uint8 {
    Overlay,
    PreEngine,
    Engine,
    PreEditor,
    Editor,
    PreGame,
    Game,
};

// 구간 수다(Game 다음).
inline constexpr usize InputPreprocessorStageCount =
    static_cast<usize>(InputPreprocessorStage::Game) + 1;

// 구간 안 위치 번호의 상한(제외)이다(48.4절). UE는 int32 전체를 받아 그만큼 빈 칸을 만들지만,
// Rocks는 큰 번호가 빈 칸 할당을 터뜨리지 않게 등록 때 거절한다(20.12절 의도한 차이).
inline constexpr usize InputPreprocessorPriorityLimit = 1024;

// 전처리기를 넣을 자리다(48.4절 — UE FInputPreprocessorRegistrationKey). priority가 IndexNone이면
// 구간 끝에 붙는다. 아니면 구간 안 그 위치에 끼우고, 구간 칸 수 이상이면 빈 칸을 채워 그 위치에
// 둔다(빈 칸은 순회에서 건너뛴다). 예: 빈 구간에 A를 2로, B를 5로 넣고 C를 2로 넣으면 C, A, B
// 순서로 본다.
//   app.AddInputPreprocessor(Move(picker), {.stage = InputPreprocessorStage::Editor});
// priority는 IndexNone이거나 InputPreprocessorPriorityLimit보다 작아야 한다(아니면
// InvalidArgument).
struct InputPreprocessorKey {
    InputPreprocessorStage stage = InputPreprocessorStage::Game;
    usize priority = IndexNone;
};

} // namespace rocks::ui
