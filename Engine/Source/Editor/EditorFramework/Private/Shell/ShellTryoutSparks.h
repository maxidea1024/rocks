#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Engine/Engine.h>

namespace rocks {

class TextLiteral;

} // namespace rocks

namespace rocks::editor {

class ShellTryoutSettings;
struct SparksSourceScan;

// Tryout이 돌릴 Sparks 프로그램의 프로젝트 재료다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절
// f-D1 — 프로젝트 Editor 타깃 출력의 목록). 하나라도 비면 스크립트 없이 돈다(엔진 전용 Strata·시험
// 셸). 문자열은 이 재료를 받는 객체보다 오래 산다.
struct ShellTryoutScripts {
    StringView projectDirectory{};
    StringView projectName{};
    StringView configuration{};
};

// 목록 경로의 inline byte 수다(넘으면 할당한다).
inline constexpr usize TryoutProgramFileBytes = 1024;

// Tryout 시작의 Sparks 단계다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1, 32.95절 EI6f1
// 리뷰 S2 — 셸 접착을 셸 밖에서 시험하려고 ShellTryout에서 나눴다): 원천·목록 판정
// (PlanSparksTryout)을 기록·알림으로 바꾸고, 목록이 있으면 `script.program_file=<목록>`을 Tryout
// 설정 boot의 봉인 전 대입으로 넘기고, Engine Subsystem 목록에 ScriptGameSubsystem과
// ScriptDebugSubsystem을 더한다.
//
// 사용(TryoutPlayer::Start):
//   ShellTryoutSparks sparks(allocator, scripts, known, &NotifyFunction, this);
//   if (!sparks.Boot(tryoutSettings)) { /* 시작 실패 */ }
//   if (!sparks.AddEngineSubsystems(subsystems, true)) { /* 시작 실패 */ }
//
// 수명: 시작 한 번 동안 쓴다(ProgramFile view는 이 객체가 살아 있는 동안). UI 스레드 전용이다.
class ShellTryoutSparks final {
public:
    // 알림 함수다(text는 정적 Loc 문구, detail은 부제 — 그 자리에서 복사한다).
    using NotifyFunction = void (*)(const TextLiteral& text, StringView detail,
                                    void* state) noexcept;

    // known은 저장 감시가 아는 지금 원천 상태다(없으면 null — 판정이 훑는다, 32.97절 b-D8). 이
    // 객체보다 오래 산다.
    ShellTryoutSparks(Allocator& allocator, ShellTryoutScripts scripts,
                      const SparksSourceScan* known, NotifyFunction notify,
                      void* notifyState) noexcept;

    ShellTryoutSparks(const ShellTryoutSparks&) = delete;
    ShellTryoutSparks& operator=(const ShellTryoutSparks&) = delete;

    // 판정 → settings.Boot(대입) → 설정 문맥 확인이다. 목록이 있어도 Tryout 설정 문맥이 없으면
    // (호스트 boot 함수 없음) Warning·알림 뒤 스크립트 없이 간다(ScriptGameSubsystem은 설정 문맥이
    // 필수 — e-D5). 반환은 settings.Boot의 결과다(거짓이면 시작 실패 — 원인 Error는 boot 함수가
    // 남겼다).
    bool Boot(ShellTryoutSettings& settings) noexcept;

    // 이번 시작이 Sparks 프로그램을 돌리는지다(Boot 뒤).
    bool Scripts() const noexcept {
        return scripts_;
    }

    // Boot가 Tryout 설정에 넘긴 목록 경로다(스크립트 없으면 빈 값).
    StringView ProgramFile() const noexcept {
        return scripts_ ? programFile_.View() : StringView();
    }

    // Scripts()면 subsystems 뒤에 ScriptGameSubsystem의 Type()을, debugs면 그 뒤에
    // ScriptDebugSubsystem의 Type()도 더한다. 디버거는 게임 하나에만 묶인다(STD386). 오류는 할당
    // 실패다.
    Result<void> AddEngineSubsystems(Array<EngineSubsystemType>& subsystems,
                                     bool debugs) const noexcept;

private:
    // 판정을 기록·알림으로 바꾼다. 목록으로 시작하면 참이다.
    bool Plan() noexcept;
    void Notify(const TextLiteral& text, StringView detail) const noexcept;

    ShellTryoutScripts material_;
    const SparksSourceScan* known_ = nullptr;
    NotifyFunction notify_ = nullptr;
    void* notifyState_ = nullptr;
    StringBuilder<TryoutProgramFileBytes> programFile_;
    bool scripts_ = false;
};

} // namespace rocks::editor
