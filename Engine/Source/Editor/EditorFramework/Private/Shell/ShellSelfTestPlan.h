#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 셸 self-test의 검사 하나다(Docs/Design/RocksStrata 16.15절).
struct ShellSelfTestCheck {
    StringView name;
    // WARP에서 잰 시간(초)이다. 나누는 데만 쓰므로 틀려도 검사 결과는 같다.
    uint32 seconds = 1;
    // self-test가 만든 프로젝트에서만 있는 검사다(콘텐츠를 바꾼다).
    bool scratchOnly = false;
    // 앞서 돌아야 하는 검사들이다(그것이 만든 것을 쓴다). 표에서 더 앞에 있다. 빈 칸은 없는 것이다.
    static constexpr usize MaxNeeds = 2;
    StringView needs[MaxNeeds]{};
};

// self-test를 고르는 인자다. 명령줄의 글 그대로다.
struct ShellSelfTestOptions {
    // 쉼표로 나눈 이름이다. 비면 전부다. 끝의 *는 앞이 같은 것 모두다.
    StringView only{};
    StringView skip{};
    // "2/3"이면 셋으로 나눈 둘째다. 비면 나누지 않는다.
    StringView part{};
};

// self-test 검사의 표다. 도는 차례다.
Span<const ShellSelfTestCheck> ShellSelfTestChecks() noexcept;

// 이번 실행이 돌 검사다. 장치도 창도 모른다.
//
// 사용 예:
//   auto plan = ShellSelfTestPlan::Make(allocator, ShellSelfTestChecks(), {.only = "Tryout"},
//   true); if (plan.Value().Begin("Tryout")) { … } if (!plan.Value().Finish()) { … }
//
// 스레드: UI 스레드 전용이다.
class ShellSelfTestPlan {
public:
    // checks 가운데 options가 고른 것을 정한다. hasScratchProject가 거짓이면 scratchOnly인 것이
    // 없는 표로 본다. checks는 이 객체보다 오래 산다. 실패는 까닭을 Error 로그로 남긴다.
    // 오류: 어느 검사와도 맞지 않는 이름, 빈 항목, 읽지 못한 part, 고른 것이 없음, 뺀 검사에 기댐
    // InvalidArgument, 할당 실패.
    static Result<ShellSelfTestPlan> Make(Allocator& allocator,
                                          Span<const ShellSelfTestCheck> checks,
                                          const ShellSelfTestOptions& options,
                                          bool hasScratchProject) noexcept;

    // 이 검사를 돌 차례인지다. 참이면 돈 것으로 적는다. 표에 없는 이름은 Error 로그를 남기고
    // Finish가 거짓이 된다.
    bool Begin(StringView name) noexcept;
    // 골랐는지만 본다(적지 않는다).
    bool IsChosen(StringView name) const noexcept;
    // 고른 것이 모두 돌았고 모르는 이름이 없었는지다. 아니면 이름마다 Error 로그를 남긴다.
    bool Finish() const noexcept;

    // 고른 검사를 이름과 시간으로 알린다. 한 줄에 하나다.
    void LogChosen() const noexcept;

    usize ChosenCount() const noexcept;
    // 고른 검사의 seconds를 더한 것이다.
    uint32 ChosenSeconds() const noexcept;

private:
    enum class State : uint8 {
        Left,
        Chosen,
        Done
    };

    ShellSelfTestPlan(Allocator& allocator, Span<const ShellSelfTestCheck> checks) noexcept
        : checks_(checks), states_(allocator) {
    }

    // list의 이름마다 맞는 검사를 marks에 적는다.
    static Result<void> Mark(StringView list, StringView option,
                             Span<const ShellSelfTestCheck> checks, bool hasScratchProject,
                             Array<bool>& marks) noexcept;
    Result<void> AddNeeds(Span<const bool> skipped) noexcept;
    Result<void> KeepPart(Allocator& allocator, StringView part) noexcept;
    usize Find(StringView name) const noexcept;

    Span<const ShellSelfTestCheck> checks_;
    Array<State> states_;
    bool hasUnknown_ = false;
};

} // namespace rocks::editor
