#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <UiWidget/Core/UserWidget.h>

namespace rocks::ui_widget_fixture {

// 애니메이션 이벤트 키·사건 결합의 컨트롤러다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.3절). MarkA·MarkB·MarkC는 trace 끝에 1·2·3을 붙인다(부른 순서를 십진
// 자리로 남긴다). Halt는 자기 재생을 모두 멈추고, Rewind·Hold는 held 재생을 되감거나 멈추고(8·4),
// Refuse는 함수 자신의 실패(Result)다. Take·Count·Global은 규칙 위반 사례(매개변수·반환 값·
// Static)다.
ROCKS_CLASS()
class AnimationFixtureScreen : public ui::UserWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit AnimationFixtureScreen(Allocator& allocator) noexcept : ui::UserWidget(allocator) {
    }

    ROCKS_FUNCTION() void MarkA() noexcept {
        trace = trace * 10 + 1;
    }

    ROCKS_FUNCTION() void MarkB() noexcept {
        trace = trace * 10 + 2;
    }

    ROCKS_FUNCTION() void MarkC() noexcept {
        trace = trace * 10 + 3;
    }

    ROCKS_FUNCTION() void Halt() noexcept {
        trace = trace * 10 + 9;
        StopAllAnimations();
    }

    // held 재생을 처음(0초)으로 되돌린다(끝나는 프레임의 키가 재생 제어를 바꾸는 사례).
    ROCKS_FUNCTION() void Rewind() noexcept {
        trace = trace * 10 + 8;
        if (held != nullptr) {
            (void)held->Seek(0);
        }
    }

    // held 재생을 일시 정지한다.
    ROCKS_FUNCTION() void Hold() noexcept {
        trace = trace * 10 + 4;
        if (held != nullptr) {
            (void)held->Pause();
        }
    }

    ROCKS_FUNCTION() Result<void> Refuse() noexcept {
        trace = trace * 10 + 7;
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ROCKS_FUNCTION() void Take(int32 value) noexcept {
        trace = trace * 10 + value;
    }

    ROCKS_FUNCTION(Pure) int64 Count() const noexcept {
        return trace;
    }

    ROCKS_FUNCTION() static void Global() noexcept {
    }

    ROCKS_PROPERTY() int64 trace = 0;
    // Rewind·Hold가 다루는 재생이다(시험이 넣는다 — 저장하지 않는다).
    ROCKS_NATIVE() ui::UserWidgetAnimation* held = nullptr;
};

} // namespace rocks::ui_widget_fixture
