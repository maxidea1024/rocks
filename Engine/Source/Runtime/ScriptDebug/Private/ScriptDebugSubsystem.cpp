#include "ScriptDebugLog.h"
#include "ScriptDebugSettings.h"

#include <Core/App/ProcessCommandLine.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <ScriptDebug/ScriptDebugSubsystem.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView ExtensionName = "ScriptDebug";

} // namespace

EngineSubsystemType ScriptDebugSubsystem::Type() noexcept {
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<ScriptGameSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<ScriptDebugSubsystem>();
    type.name = "ScriptDebug";
    type.dependencies = dependencies;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<ScriptDebugSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

ScriptDebugSubsystem::ScriptDebugSubsystem(Allocator& allocator) noexcept : allocator_(allocator) {
}

ScriptDebugSubsystem::~ScriptDebugSubsystem() = default;

Result<void> ScriptDebugSubsystem::OpenOwnService() noexcept {
    auto created = UniquePtr<ScriptDebugService>::TryMake(allocator_, allocator_, pump_);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    // 실행 파일 이름이 곧 게임 이름이다.
    StringView name = "Game";
    if (ProcessCommandLine::IsCaptured()) {
        if (auto base = Path::BaseFileName(ProcessCommandLine::Get().ExecutablePath())) {
            name = base.Value();
        }
    }

    if (auto opened = created.Value()->Open(name, "Game"); !opened) {
        Log::Error(LogScriptDebug,
                   "Scripts of this game cannot be debugged: the debug channel could not be "
                   "opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return Result<void>::Success();
    }

    own_ = Move(created.Value());
    service_ = own_.Get();
    return Result<void>::Success();
}

Result<void> ScriptDebugSubsystem::Initialize(Engine& engine) noexcept {
    pump_.engine = &engine;
    service_ = ScriptDebugService::Active();
    if (service_ == nullptr && script_debug_detail::DebugVar.Get()) {
        if (auto opened = OpenOwnService(); !opened) {
            return opened;
        }
    }

    if (service_ == nullptr) {
        return Result<void>::Success();
    }

    ScriptSession& session = engine.GetSubsystem<ScriptGameSubsystem>()->Session();
    auto objects = UniquePtr<ScriptDebugObjects>::TryMake(allocator_, allocator_, engine, session);
    if (!objects) {
        return Result<void>::Failure(objects.Error());
    }

    objects_ = Move(objects.Value());
    return session.AddExtension({ExtensionName, this, &Install, &OnBound});
}

void ScriptDebugSubsystem::OnFrameBegin(Engine&) noexcept {
    if (service_ != nullptr) {
        service_->Controller().Poll();
    }
}

void ScriptDebugSubsystem::Deinitialize(Engine& engine) noexcept {
    Unbind();
    // session과 runtime은 이 subsystem보다 오래 산다(ScriptGameSubsystem이 나중에 닫는다).
    if (objects_) {
        ScriptSession& session = engine.GetSubsystem<ScriptGameSubsystem>()->Session();
        session.RemoveExtension(ExtensionName);
        if (ScriptRuntime* const runtime = session.Runtime()) {
            runtime->RemoveListener(this);
        }
    }

    service_ = nullptr;
    own_.Reset();
}

Result<void> ScriptDebugSubsystem::Install(void* context, ScriptSession&, ScriptRuntime& runtime,
                                           StringBuilderBase& reason) noexcept {
    ScriptRuntimeListener listener;
    listener.context = context;
    listener.closed = &OnClosed;
    auto added = runtime.AddListener(listener);
    if (!added) {
        reason.Append("the script debugger could not observe the end of the runtime");
    }

    return added;
}

void ScriptDebugSubsystem::OnBound(void* context, ScriptSession& session, World& world) noexcept {
    ScriptDebugSubsystem& self = *static_cast<ScriptDebugSubsystem*>(context);
    ScriptDebugController& controller = self.service_->Controller();
    // 다음 레벨로 가도 session은 그대로다.
    if (!self.bound_) {
        auto bound = controller.Bind(session.Runtime()->Session(), *self.objects_);
        if (!bound) {
            Log::Warning(LogScriptDebug,
                         "Scripts of World {World} are not debugged: another game of this program "
                         "is already debugged ({Error})",
                         world.Name(), ErrorCodeName(bound.Error()));
            return;
        }

        self.bound_ = true;
    }

    // 첫 Awake의 breakpoint도 멈추도록 정해질 때까지 기다린다. 디버거가 붙기를 기다리는 것은 첫
    // World뿐이다: 디버거를 뗀 게임은 다음 레벨로 그대로 간다.
    const bool untilAttached = !self.waited_ && script_debug_detail::DebugWaitVar.Get();
    self.waited_ = true;
    controller.WaitForStart(untilAttached);
}

void ScriptDebugSubsystem::OnClosed(void* context, ScriptRuntime&) noexcept {
    static_cast<ScriptDebugSubsystem*>(context)->Unbind();
}

void ScriptDebugSubsystem::Unbind() noexcept {
    if (bound_) {
        bound_ = false;
        service_->Controller().Unbind();
    }
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptDebugSubsystem)
