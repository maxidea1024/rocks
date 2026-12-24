#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <Engine/Engine.h>
#include <ScriptRuntime/ScriptAccess.h>

namespace rocks {

class ScriptProgramHost;
class World;

namespace config {
class ConfigContext;
} // namespace config

// `sparks.eval.enabled`(부팅, 기본 거짓), `sparks.eval.budget_instructions`와 콘솔 명령
// `sparks.eval <소스>`를 등록한다. 모듈 RegisterSettings가 부르고, 호스트 없이 설정 문맥을 만드는
// 시험도 부른다. 오류는 ConfigContext::Register·RegisterConsoleRegion과 같다.
ROCKS_SCRIPTEVAL_API Result<void>
RegisterScriptEvalSettings(config::ConfigContext& context) noexcept;

// 보낸 소스가 어떻게 끝났는지다.
enum class ScriptEvalStatus : uint8 {
    // 끝까지 돌았다.
    Done,
    // 컴파일되지 않았다. 아무것도 돌지 않았다.
    CompileError,
    // 권한 밖의 기능을 쓴다. 아무것도 돌지 않았다.
    Denied,
    // 도는 중에 멈췄다(fault나 실패한 `try`). 그때까지 한 쓰기는 남는다.
    Faulted
};

// 상태 이름이다(정적 문자열, 예: "CompileError").
ROCKS_SCRIPTEVAL_API const char* ScriptEvalStatusName(ScriptEvalStatus status) noexcept;

struct ScriptEvalOptions {
    // 보낸 소스의 권한이다. 기본은 World 안의 상태만 다룬다(언어 12.8절의 ModSafe).
    ScriptPermissions permissions = ScriptPermissions::None;
    // 여러 모듈이 같은 이름을 공개할 때 고를 모듈의 import 경로다(`Combat.Score`).
    StringView module;
};

struct ScriptEvalOutcome {
    explicit ScriptEvalOutcome(Allocator& allocator) noexcept
        : value(allocator), diagnostics(allocator), reason(allocator) {
    }

    ScriptEvalStatus status = ScriptEvalStatus::Done;
    // 마지막 식의 값이다(`3`, `"Door"`, `Array<int>` 등 디버거와 같은 표기). 값이 없으면 비었다.
    String value;
    // CompileError일 때의 진단이다. 한 줄에 하나이고 줄·열은 보낸 소스 기준이다.
    String diagnostics;
    // Denied·Faulted의 까닭이다(영어 한 줄).
    String reason;
    // 실행한 명령 수다.
    uint64 steps = 0;
};

// 실행 중인 게임에 보낸 Sparks 문장을 컴파일해 그 World에서 돌린다(Docs/Design/
// SparksRelease.ko.md 8절). 개발용 콘솔과 도구가 쓴다.
//
// 이 실행 파일의 정책(build::CurrentScriptPolicy)이 eval을 담았고 `sparks.eval.enabled`가 참이어야
// 돈다. 소스는 게임 모듈이 공개한 이름을 import 없이 쓴다. 문장과 식만 받는다: 선언, `await`,
// `Launch`는 쓸 수 없다. 기다리는 일은 그것을 `Launch`로 시작하는 메서드를 불러서 한다.
//
// 호스트 연결: ScriptEval 모듈이 엔진 Subsystem catalog에 올린다. ScriptGameSubsystem이 있고
// EngineConfig::moduleSubsystems가 참인 Engine에 생긴다.
//
// 사용 예:
//   auto* eval = engine.GetSubsystem<ScriptEvalSubsystem>();
//   ScriptEvalOutcome outcome(allocator);
//   StringBuilder<256> reason(allocator);
//   if (!eval->Run(world, "TotalOf(3) * 2", {}, outcome, reason)) {
//       // 돌릴 수 없었다. reason을 보여 준다.
//   } else if (outcome.status == ScriptEvalStatus::Done) {
//       // outcome.value == "12"
//   }
//
// 스레드: Engine과 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTEVAL_API ScriptEvalSubsystem final : public EngineSubsystem {
public:
    // 생성 정보다(이름 "ScriptEval", 필수 의존 ScriptGameSubsystem).
    static EngineSubsystemType Type() noexcept;

    explicit ScriptEvalSubsystem(Allocator& allocator) noexcept;
    ~ScriptEvalSubsystem() override;
    ScriptEvalSubsystem(const ScriptEvalSubsystem&) = delete;
    ScriptEvalSubsystem& operator=(const ScriptEvalSubsystem&) = delete;

    Result<void> Initialize(Engine& engine) noexcept override;
    void Deinitialize(Engine& engine) noexcept override;

    // source를 world에서 돌리고 결과를 out에 둔다(이전 내용은 지운다). 돌아올 때 결과가 정해져
    // 있다. 컴파일 오류·권한 거부·fault는 실패가 아니라 out의 상태다. fault가 나도 World는 되돌리지
    // 않는다. 명령 수의 상한은 `sparks.eval.budget_instructions`다.
    // 실패(reason에 영어 한 줄, 아무것도 돌지 않았다):
    //   - 이 실행 파일이 eval을 담지 않았으면 Unsupported, `sparks.eval.enabled`가 거짓이면
    //     PermissionDenied.
    //   - world가 지금 이 게임의 스크립트를 돌리는 World가 아니면 InvalidArgument.
    //   - 스크립트가 부른 함수 안이면 Busy.
    //   - 프로그램에 선언 묶음이 없으면 NotFound(`sparks build --declarations`), 다른 컴파일러나
    //   다른
    //     프로그램의 묶음이면 Unsupported, 깨졌으면 CorruptData.
    //   - source가 sparks::MaxSnippetBytes를 넘거나 아직 놓지 못한 소스가 너무 많으면
    //     CapacityExceeded. 이 실행 파일이 뺀 코드를 부르면 링크의 오류.
    //   - 할당 실패 OutOfMemory.
    Result<void> Run(World& world, StringView source, const ScriptEvalOptions& options,
                     ScriptEvalOutcome& out, StringBuilderBase& reason) noexcept;

    // 스크립트를 돌리는 World다(콘솔 명령의 대상). 없으면 null이다.
    World* ActiveWorld() const noexcept;

private:
    struct Compiler;

    // 지금 게임 프로그램의 컴파일러를 연다. 같은 프로그램이면 연 것을 쓴다.
    Result<void> OpenCompiler(StringBuilderBase& reason) noexcept;

    Allocator& allocator_;
    ScriptProgramHost* host_ = nullptr;
    config::ConfigContext* boundSettings_ = nullptr;
    UniquePtr<Compiler> compiler_;
    bool enabled_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptEvalSubsystem, ROCKS_SCRIPTEVAL_API)
