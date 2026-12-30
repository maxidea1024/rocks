#include <GameplayDebugger/GameplayDebuggerLine.h>

// 보고서의 줄이다(Docs/Design/GameplayDebugger 3.1절).
namespace rocks {

GameplayDebuggerLine& GameplayDebuggerLine::At(float x) noexcept {
    nextX_ = x;
    return *this;
}

GameplayDebuggerLine& GameplayDebuggerLine::Background(Color color) noexcept {
    batch_.SetLineBackground(color);
    return *this;
}

GameplayDebuggerLine& GameplayDebuggerLine::Bar(float x, float width, float fraction,
                                                Color color) noexcept {
    batch_.AddLineBar(x, width, fraction, color);
    return *this;
}

GameplayDebuggerLine& GameplayDebuggerLine::AppendText(Color color, StringView text) noexcept {
    if (nextX_ >= 0.0f) {
        batch_.AddRunAt(nextX_, text, color);
        nextX_ = DebugTextRunFollows;
    } else {
        batch_.AddRun(text, color);
    }

    return *this;
}

} // namespace rocks
