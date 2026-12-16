#include <ScriptLevelHooks/ScriptWorldRegistryBinder.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <World/Subsystem.h>
#include <World/World.h>
#include "ScriptLevelHooksLog.h"

// 레벨 임시 Registry의 Sparks 묶기(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D6).
namespace rocks {

namespace {

// 묶기 실패 사유 한 줄의 inline 크기다.
constexpr usize BinderReasonBytes = 256;

ScriptProgramHost* FindWorldHost(World& world) noexcept {
    return static_cast<ScriptProgramHost*>(
        world.FindOuterSubsystem(SubsystemKeyOf<ScriptProgramHost>()));
}

} // namespace

ScriptWorldRegistryBinder::ScriptWorldRegistryBinder(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), host_(FindWorldHost(world)), types_(&world.Objects().Types()),
      owner_(platform::CurrentThreadId()) {
    context_.world = &world;
}

ScriptWorldRegistryBinder::ScriptWorldRegistryBinder(Allocator& allocator, ScriptProgramHost* host,
                                                     const TypeRegistry& types,
                                                     const ScriptRegistryContext& context) noexcept
    : allocator_(allocator), host_(host), types_(&types), context_(context),
      owner_(platform::CurrentThreadId()) {
    if (context.world != nullptr) {
        Log::Error(LogScriptLevelHooks,
                   "ScriptWorldRegistryBinder got a World in its registry context; give the "
                   "tags and settings instead (every Bind is refused)");
        contextRefused_ = true;
    }
}

ScriptWorldRegistryBinder::~ScriptWorldRegistryBinder() {
    // 합류 session은 임시 Registry 함수표를 쥔다 — 풀지 못한 채 버리면 등록이 해제된 기록을
    // 가리킨다.
    if (joined_) {
        Log::Fatal(LogScriptLevelHooks,
                   "ScriptWorldRegistryBinder was destroyed while a temporary registry is still "
                   "bound (its Release failed)");
    }
}

Result<void> ScriptWorldRegistryBinder::SetHost(ScriptProgramHost* host) noexcept {
    if (registry_ != nullptr) {
        Log::Error(LogScriptLevelHooks, "ScriptWorldRegistryBinder could not change its Sparks "
                                        "program host: a temporary registry is still bound");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    host_ = host;
    reported_ = nullptr;
    reportedAny_ = false;
    return Result<void>::Success();
}

Result<void> ScriptWorldRegistryBinder::Bind(ObjectRegistry& registry) const noexcept {
    if (platform::CurrentThreadId() != owner_) {
        Log::Error(LogScriptLevelHooks,
                   "ScriptWorldRegistryBinder::Bind was called off the thread that made it; Sparks "
                   "classes cannot be bound there");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const char* why = contextRefused_        ? "its registry context gives a World"
                      : registry_ != nullptr ? "another temporary registry is still bound"
                      : &registry.Types() != types_
                          ? "the registry uses another type registry than the Sparks program"
                          : nullptr;
    if (why != nullptr) {
        Log::Error(LogScriptLevelHooks,
                   "ScriptWorldRegistryBinder could not bind a temporary registry: {Reason}", why);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 프로그램이 없으면 묶을 것이 없다(원인은 이미 알렸다 — 셸 알림·쿠킹 준비 Error, R3).
    if (host_ == nullptr) {
        registry_ = &registry;
        return Result<void>::Success();
    }

    auto made =
        UniquePtr<ScriptProgramHost>::TryMake(allocator_, allocator_, host_->Session().TypeShare());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ScriptProgramHost& joined = *made.Value();
    StringBuilder<BinderReasonBytes> reason(allocator_);
    Result<void> bound = joined.OpenJoined(*host_);
    if (bound) {
        bound = joined.Session().BindRegistry(registry, registry.OwnerAccess(), context_, reason);
    } else {
        (void)reason.TryAppendFormat("the program could not be joined ({})",
                                     ErrorCodeName(bound.Error()));
    }

    if (!bound) {
        // 묶기가 실패해도 등록 되돌리기가 막히면 session이 registry에 묶인 채 남는다. 풀기를 다시
        // 해 보고, 그래도 묶였거나 닫지 못하면 묶인 성공으로 돌려 레벨 쪽 Release가 다시 풀게
        // 한다(LevelScriptHooks 계약 — 실패한 Bind 뒤에는 Release가 오지 않는다).
        Result<void> undone = Result<void>::Success();
        if (joined.Session().BoundRegistry() == &registry) {
            undone = joined.Session().ReleaseRegistry(registry);
        }

        if (undone) {
            undone = joined.Close();
        }

        if (!undone) {
            Log::Error(LogScriptLevelHooks,
                       "ScriptWorldRegistryBinder could not undo a failed bind ({Error}); the "
                       "temporary registry stays bound until its Release",
                       ErrorCodeName(undone.Error()));
            joined_ = Move(made.Value());
            registry_ = &registry;
            return Result<void>::Success();
        }

        if (bound.Error() == ErrorCode::OutOfMemory) {
            return bound;
        }

        ReportUnavailable(reason.View());
        registry_ = &registry;
        return Result<void>::Success();
    }

    joined_ = Move(made.Value());
    registry_ = &registry;
    return Result<void>::Success();
}

void ScriptWorldRegistryBinder::Release(ObjectRegistry& registry) const noexcept {
    if (platform::CurrentThreadId() != owner_ || registry_ != &registry) {
        Log::Error(LogScriptLevelHooks,
                   "ScriptWorldRegistryBinder::Release got a registry it did not bind on this "
                   "thread");
        return;
    }

    if (joined_) {
        // 실패한 Bind가 남긴 합류는 이미 풀렸을 수 있다(닫기만 남음).
        Result<void> released = Result<void>::Success();
        if (joined_->Session().BoundRegistry() == &registry) {
            released = joined_->Session().ReleaseRegistry(registry);
        }

        if (!released) {
            Log::Error(
                LogScriptLevelHooks,
                "ScriptWorldRegistryBinder could not release a temporary registry ({Error}); "
                "it stays bound",
                ErrorCodeName(released.Error()));
            return;
        }

        if (auto closed = joined_->Close(); !closed) {
            Log::Error(LogScriptLevelHooks,
                       "ScriptWorldRegistryBinder could not close its joined host ({Error}); it "
                       "stays bound",
                       ErrorCodeName(closed.Error()));
            return;
        }

        joined_.Reset();
    }

    registry_ = nullptr;
}

void ScriptWorldRegistryBinder::ReportUnavailable(StringView reason) const noexcept {
    const ScriptProgram* program = host_->CurrentProgram();
    if (reportedAny_ && program == reported_) {
        return;
    }

    reported_ = program;
    reportedAny_ = true;
    Log::Error(LogScriptLevelHooks,
               "Sparks classes are unavailable in a temporary level registry: {Reason}; levels "
               "with Sparks classes fail there",
               reason);
}

} // namespace rocks
