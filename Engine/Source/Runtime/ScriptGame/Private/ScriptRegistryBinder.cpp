#include <ScriptGame/ScriptRegistryBinder.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include "ScriptGameLog.h"

// 임시 Registry의 Sparks 묶기다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절).
namespace rocks {

namespace {

// 묶기 실패 사유 한 줄의 inline 크기다.
constexpr usize RegistryBinderReasonBytes = 256;

} // namespace

ScriptRegistryBinder::ScriptRegistryBinder(Allocator& allocator, TypeRegistry& types) noexcept
    : allocator_(allocator), types_(types), fromWorld_(true),
      bindThread_(platform::CurrentThreadId()), bindings_(allocator) {
}

ScriptRegistryBinder::ScriptRegistryBinder(Allocator& allocator, TypeRegistry& types,
                                           const ScriptRegistryContext& context) noexcept
    : allocator_(allocator), types_(types), context_(context),
      bindThread_(platform::CurrentThreadId()), bindings_(allocator) {
    if (context.world != nullptr) {
        Log::Error(LogScriptGame,
                   "ScriptRegistryBinder got a World in its registry context; give the tags and "
                   "settings instead (every Bind is refused)");
        contextRefused_ = true;
    }
}

ScriptRegistryBinder::~ScriptRegistryBinder() {
    if (installed_) {
        (void)types_.SetTemporaryRegistryBinder(nullptr);
    }

    // 합류 session은 임시 Registry 함수표를 쥔다. 풀지 못한 채 버리면 등록이 해제된 기록을
    // 가리킨다.
    for (const Binding& binding : bindings_) {
        if (binding.joined) {
            Log::Fatal(LogScriptGame,
                       "ScriptRegistryBinder was destroyed while a temporary registry is still "
                       "bound (its Release failed)");
        }
    }
}

Result<void> ScriptRegistryBinder::Install() noexcept {
    if (auto set = types_.SetTemporaryRegistryBinder(this); !set) {
        Log::Error(LogScriptGame,
                   "The Sparks runtime could not be offered to temporary registries ({Error}); "
                   "copying, cooking and expanding assets with Sparks classes fails",
                   ErrorCodeName(set.Error()));
        return set;
    }

    installed_ = true;
    return Result<void>::Success();
}

Result<void> ScriptRegistryBinder::SetHost(ScriptProgramHost* host) noexcept {
    if (!bindings_.IsEmpty()) {
        Log::Error(LogScriptGame, "ScriptRegistryBinder could not change its Sparks program host: "
                                  "a temporary registry is still bound");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    host_ = host;
    reported_ = nullptr;
    reportedAny_ = false;
    return Result<void>::Success();
}

Result<void> ScriptRegistryBinder::SetBindThread(uint64 thread) noexcept {
    if (thread == bindThread_) {
        return Result<void>::Success();
    }

    if (!bindings_.IsEmpty()) {
        Log::Error(LogScriptGame, "ScriptRegistryBinder could not change its bind thread: a "
                                  "temporary registry is still bound");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bindThread_ = thread;
    return Result<void>::Success();
}

usize ScriptRegistryBinder::Find(const ObjectRegistry& registry) const noexcept {
    usize at = 0;
    while (at < bindings_.Size() && bindings_[at].registry != &registry) {
        ++at;
    }

    return at;
}

Result<void> ScriptRegistryBinder::Bind(ObjectRegistry& registry) const noexcept {
    if (platform::CurrentThreadId() != bindThread_) {
        Log::Error(LogScriptGame,
                   "ScriptRegistryBinder::Bind was called off its bind thread; Sparks "
                   "classes cannot be bound there");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const char* why = contextRefused_                      ? "its registry context gives a World"
                      : Find(registry) != bindings_.Size() ? "the registry is already bound"
                      : &registry.Types() != &types_
                          ? "the registry uses another type registry than the "
                            "Sparks program"
                          : nullptr;
    if (why != nullptr) {
        Log::Error(LogScriptGame,
                   "ScriptRegistryBinder could not bind a temporary registry: {Reason}", why);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 실패한 묶기가 남긴 공유 등록은 다음 묶기가 이어 쓰지 않는다(그사이 host가 바뀔 수 있다).
    if (bindings_.IsEmpty()) {
        share_.Reset();
    }

    // 묶은 뒤에는 실패할 수 없게 자리를 먼저 잡는다.
    if (auto reserved = bindings_.TryReserve(bindings_.Size() + 1); !reserved) {
        return reserved;
    }

    Binding binding;
    binding.registry = &registry;
    // 프로그램이 없으면 묶을 것이 없다(원인은 host를 열지 못한 쪽이 이미 알렸다).
    if (host_ == nullptr) {
        return bindings_.TryPushBack(Move(binding));
    }

    ScriptRegistryContext context = context_;
    if (fromWorld_) {
        context.world = host_->Session().BoundWorld();
        if (context.world == nullptr) {
            ReportUnavailable("no World runs the Sparks program");
            return bindings_.TryPushBack(Move(binding));
        }
    }

    // 같은 TypeRegistry에 함께 묶인 runtime은 등록 하나를 나눈다(따로 등록하면 AlreadyExists다).
    ScriptTypeShare* share = share_ ? share_.Get() : host_->Session().TypeShare();
    if (share == nullptr) {
        auto shared = UniquePtr<ScriptTypeShare>::TryMake(allocator_, allocator_, types_);
        if (!shared) {
            return Result<void>::Failure(shared.Error());
        }

        share_ = Move(shared.Value());
        share = share_.Get();
    }

    auto made = UniquePtr<ScriptProgramHost>::TryMake(allocator_, allocator_, share);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ScriptProgramHost& joined = *made.Value();
    StringBuilder<RegistryBinderReasonBytes> reason(allocator_);
    Result<void> bound = joined.OpenJoined(*host_);
    if (bound) {
        bound = joined.Session().BindRegistry(registry, registry.OwnerAccess(), context, reason);
    } else {
        reason.AppendFormat("the program could not be joined ({})", ErrorCodeName(bound.Error()));
    }

    if (bound) {
        binding.joined = Move(made.Value());
        return bindings_.TryPushBack(Move(binding));
    }

    // 묶기가 실패해도 등록 되돌리기가 막히면 session이 registry에 묶인 채 남는다. 풀기를 다시 해
    // 보고, 그래도 묶였거나 닫지 못하면 묶인 성공으로 돌려 부른 쪽의 Release가 다시 풀게 한다
    // (실패한 Bind 뒤에는 Release가 오지 않는다).
    Result<void> undone = Result<void>::Success();
    if (joined.Session().BoundRegistry() == &registry) {
        undone = joined.Session().ReleaseRegistry(registry);
    }

    if (undone) {
        undone = joined.Close();
    }

    if (!undone) {
        Log::Error(LogScriptGame,
                   "ScriptRegistryBinder could not undo a failed bind ({Error}); the temporary "
                   "registry stays bound until its Release",
                   ErrorCodeName(undone.Error()));
        binding.joined = Move(made.Value());
        return bindings_.TryPushBack(Move(binding));
    }

    if (bound.Error() == ErrorCode::OutOfMemory) {
        return bound;
    }

    ReportUnavailable(reason.View());
    return bindings_.TryPushBack(Move(binding));
}

void ScriptRegistryBinder::Release(ObjectRegistry& registry) const noexcept {
    const bool owner = platform::CurrentThreadId() == bindThread_;
    const usize at = owner ? Find(registry) : 0;
    if (!owner || at == bindings_.Size()) {
        Log::Error(LogScriptGame,
                   "ScriptRegistryBinder::Release got a registry it did not bind on this thread");
        return;
    }

    if (ScriptProgramHost* joined = bindings_[at].joined.Get()) {
        // 실패한 Bind가 남긴 합류는 이미 풀렸을 수 있다(닫기만 남음).
        Result<void> released = Result<void>::Success();
        if (joined->Session().BoundRegistry() == &registry) {
            released = joined->Session().ReleaseRegistry(registry);
        }

        if (released) {
            released = joined->Close();
        }

        if (!released) {
            Log::Error(LogScriptGame,
                       "ScriptRegistryBinder could not release a temporary registry ({Error}); it "
                       "stays bound",
                       ErrorCodeName(released.Error()));
            return;
        }
    }

    (void)bindings_.TryRemoveAt(at);
    if (bindings_.IsEmpty()) {
        share_.Reset();
    }
}

void ScriptRegistryBinder::ReportUnavailable(StringView reason) const noexcept {
    const ScriptProgram* program = host_->CurrentProgram();
    if (reportedAny_ && program == reported_) {
        return;
    }

    reported_ = program;
    reportedAny_ = true;
    Log::Error(LogScriptGame,
               "Sparks classes are unavailable in a temporary registry: {Reason}; copying, cooking "
               "or expanding an asset that uses them fails",
               reason);
}

} // namespace rocks
