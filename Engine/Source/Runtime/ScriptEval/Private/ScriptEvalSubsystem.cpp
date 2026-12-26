#include <ScriptEval/ScriptEvalSubsystem.h>

#include <Config/ConfigContext.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Move.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksCompiler/ScriptDeclarations.h>
#include <SparksCompiler/Snippet.h>
#include "ScriptEvalLog.h"
#include "ScriptEvalSettings.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptEvalSubsystem)

// 보낸 Sparks 소스를 도는 게임에서 돌리는 엔진
// Subsystem이다(Docs/Design/SparksRelease.ko.md 8.3절).
namespace rocks {

// 연 컴파일러와 그 선언 묶음의 프로그램이다.
struct ScriptEvalSubsystem::Compiler {
    explicit Compiler(Allocator& allocator) noexcept : snippet(allocator) {
    }

    sparks::SnippetCompiler snippet;
    ContentHash program;
    ContentHash declarations; // 묶음의 byte. 모듈이 그대로여도 manifest·사전·ID가 바뀔 수 있다
};

namespace {

void DescribeFault(const ScriptSnippetOutcome& run, StringBuilderBase& reason) noexcept {
    if (run.outcome == sparks::VmOutcome::Ended) {
        reason.AppendFormat("a 'try' failed with {}", run.value.View());
    } else {
        reason.Append(sparks::VmFaultKindName(run.fault));
    }

    if (!run.faultModule.IsEmpty()) {
        reason.AppendFormat(" in {}, line {}", run.faultModule.View(), run.faultLine);
    } else if (run.faultLine > sparks::SnippetLinesBefore) {
        reason.AppendFormat(" at line {}", run.faultLine - sparks::SnippetLinesBefore);
    }

    reason.Append("; what it changed before that stays");
}

} // namespace

const char* ScriptEvalStatusName(ScriptEvalStatus status) noexcept {
    switch (status) {
    case ScriptEvalStatus::Done:
        return "Done";
    case ScriptEvalStatus::CompileError:
        return "CompileError";
    case ScriptEvalStatus::Denied:
        return "Denied";
    case ScriptEvalStatus::Faulted:
        return "Faulted";
    }

    return "Unknown";
}

EngineSubsystemType ScriptEvalSubsystem::Type() noexcept {
    static const SubsystemKey required[] = {SubsystemKeyOf<ScriptGameSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<ScriptEvalSubsystem>();
    type.name = "ScriptEval";
    type.dependencies = required;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<ScriptEvalSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

ScriptEvalSubsystem::ScriptEvalSubsystem(Allocator& allocator) noexcept : allocator_(allocator) {
}

ScriptEvalSubsystem::~ScriptEvalSubsystem() = default;

Result<void> ScriptEvalSubsystem::Initialize(Engine& engine) noexcept {
    // 필수 의존이라 언제나 있고, 설정 문맥도 그것이 요구한다.
    host_ = &engine.GetSubsystem<ScriptGameSubsystem>()->ProgramHost();
    enabled_ = script_eval_detail::EnabledVar.Get();
    if (enabled_ && !build::CurrentScriptPolicy().eval) {
        Log::Error(LogScriptEval, "sparks.eval.enabled is on, but this executable was built "
                                  "without source eval (TargetRules.ScriptEval)");
    }

    boundSettings_ = engine.Settings();
    if (auto bound = boundSettings_->BindCommand(script_eval_detail::EvalCommand, *this); !bound) {
        Log::Warning(LogScriptEval, "The console command sparks.eval could not be bound ({Error})",
                     ErrorCodeName(bound.Error()));
    }

    return Result<void>::Success();
}

void ScriptEvalSubsystem::Deinitialize(Engine&) noexcept {
    (void)boundSettings_->UnbindCommand(script_eval_detail::EvalCommand, *this);
    compiler_.Reset();
    host_ = nullptr;
}

World* ScriptEvalSubsystem::ActiveWorld() const noexcept {
    return host_ != nullptr ? host_->Session().BoundWorld() : nullptr;
}

Result<void> ScriptEvalSubsystem::OpenCompiler(StringBuilderBase& reason) noexcept {
    const ScriptProgram* const program = host_->GameProgram();
    if (program == nullptr || program->Declarations().IsEmpty()) {
        reason.Append("the script program of this game has no declarations; build it with "
                      "sparks build --declarations");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const ContentHash identity = sparks::HashScriptProgram(program->Modules());
    const ContentHash bytes = ContentHasher::Hash(program->Declarations());
    if (compiler_ && compiler_->program == identity && compiler_->declarations == bytes) {
        return Result<void>::Success();
    }

    compiler_.Reset();
    sparks::ScriptDeclarations declarations(allocator_);
    if (auto read = declarations.Read(program->Declarations(), identity, reason); !read) {
        return read;
    }

    auto made = UniquePtr<Compiler>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->program = identity;
    made.Value()->declarations = bytes;
    if (auto opened = made.Value()->snippet.Open(Move(declarations), reason); !opened) {
        return opened;
    }

    compiler_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> ScriptEvalSubsystem::Run(World& world, StringView source,
                                      const ScriptEvalOptions& options, ScriptEvalOutcome& out,
                                      StringBuilderBase& reason) noexcept {
    out.status = ScriptEvalStatus::Done;
    out.value.Clear();
    out.diagnostics.Clear();
    out.reason.Clear();
    out.steps = 0;
    if (!build::CurrentScriptPolicy().eval) {
        reason.Append("this executable was built without source eval (TargetRules.ScriptEval)");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!enabled_) {
        reason.Append("source eval is off in this game (sparks.eval.enabled)");
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    ScriptRuntime* const runtime = ActiveWorld() == &world ? host_->Session().Runtime() : nullptr;
    if (runtime == nullptr) {
        reason.Append("this world does not run the scripts of this game");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (runtime->InEntry()) {
        reason.Append("script code is running; send the source after it returns");
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto opened = OpenCompiler(reason); !opened) {
        return opened;
    }

    auto code = UniquePtr<sparks::BytecodeModule>::TryMake(allocator_, allocator_);
    if (!code) {
        return Result<void>::Failure(code.Error());
    }

    StringBuilder<> text(allocator_);
    auto compiled = compiler_->snippet.Compile(source, options.module, *code.Value(), text);
    if (!compiled) {
        reason.Append(compiled.Error() == ErrorCode::CapacityExceeded
                          ? "the source is longer than 64 KiB"
                          : "the source could not be compiled");
        return Result<void>::Failure(compiled.Error());
    }

    if (!compiled.Value()) {
        out.status = ScriptEvalStatus::CompileError;
        return text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                : out.diagnostics.TryAssign(text.View());
    }

    if (auto allowed = runtime->Host().CheckModuleAccess(*code.Value(), options.permissions, text);
        !allowed) {
        if (allowed.Error() != ErrorCode::PermissionDenied) {
            reason.Append(text.View());
            return allowed;
        }

        out.status = ScriptEvalStatus::Denied;
        return text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                : out.reason.TryAssign(text.View());
    }

    ScriptSnippetOutcome run(allocator_);
    if (auto ran = runtime->RunSnippet(Move(code.Value()),
                                       static_cast<uint64>(script_eval_detail::BudgetVar.Get()),
                                       run, reason);
        !ran) {
        return ran;
    }

    out.steps = run.steps;
    if (run.outcome == sparks::VmOutcome::Returned) {
        out.value = Move(run.value);
        return Result<void>::Success();
    }

    out.status = ScriptEvalStatus::Faulted;
    DescribeFault(run, text);
    return text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                            : out.reason.TryAssign(text.View());
}

} // namespace rocks
