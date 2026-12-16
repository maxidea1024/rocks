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
    return Result<void>::Success();
}

Result<void> ScriptWorldRegistryBinder::Bind(ObjectRegistry& registry) const noexcept {
    if (platform::CurrentThreadId() != owner_) {
        Log::Error(LogScriptLevelHooks,
                   "ScriptWorldRegistryBinder::Bind was called off the thread that owns the type "
                   "registry; Sparks classes cannot be bound there");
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
        reason.Append("the program could not be joined");
    }

    if (!bound) {
        // 묶지 못한 합류 session에는 runtime이 없다 — 닫기는 실패하지 않는다.
        if (auto closed = joined.Close(); !closed) {
            Log::Error(LogScriptLevelHooks,
                       "ScriptWorldRegistryBinder could not close a joined host that failed to "
                       "bind ({Error})",
                       ErrorCodeName(closed.Error()));
            joined_ = Move(made.Value());
            registry_ = &registry;
            return Result<void>::Failure(closed.Error());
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
        if (auto released = joined_->Session().ReleaseRegistry(registry); !released) {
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
    if (program == reported_) {
        return;
    }

    reported_ = program;
    Log::Error(LogScriptLevelHooks,
               "Sparks classes are unavailable in a temporary level registry: {Reason}; levels "
               "with Sparks classes fail there",
               reason);
}

} // namespace rocks
