// Sparks World 서비스(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1c)와 WorldService
// 호스트(15-EI3f.ko.md 19.3·19.5절).
#include "ScriptWorldHooks.h"
#include "ScriptWorldLog.h"

#include <Base/InitializerList.h>

#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptAudioSystem.generated.h>
#include <ScriptWorld/ScriptInputSystem.generated.h>
#include <ScriptWorld/ScriptPhysicsSystem.generated.h>
#include <ScriptWorld/ScriptRenderingSystem.generated.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/WorldService.generated.h>
#include <World/Physics/HitResult.generated.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptWorldSubsystem)

namespace rocks {

namespace {

// 서비스를 만드는 World다: Game·Tryout 종류(WorldSubsystemGameOnly)나 레벨 편집 World(Editor —
// 35장 32.102절 f3-D3, 편집 모드)이고 바깥 계층이 스크립트 session을 내놓는다(32.93절 f-D1 —
// catalog로 올리므로 스크립트 session 소유자가 없는 호스트·프로그램 없는 Tryout의 World에는 생기지
// 않는다). 미리보기·프리팹 편집 World는 session을 받지 않는다(f3-D3).
bool WantsScripts(const void* owner) noexcept {
    const World& world = *static_cast<const World*>(owner);
    return (WorldSubsystemGameOnly(owner) || world.Kind() == WorldKind::Editor) &&
           world.FindOuterSubsystem(SubsystemKeyOf<ScriptSession>()) != nullptr;
}

constexpr EngineStage ScriptStages[] = {EngineStage::ScriptInput, EngineStage::ScriptStarted,
                                        EngineStage::ScriptFixedResume, EngineStage::ScriptResume,
                                        EngineStage::ScriptFrameEnd};

// 자리 콜백의 runtime이다(묶음이 풀렸으면 nullptr — 자리는 Shutdown이 먼저 비우므로 계약 밖).
ScriptRuntime* RuntimeOf(void* user) noexcept {
    ScriptSession* session = static_cast<ScriptWorldSubsystem*>(user)->Session();
    return session != nullptr ? session->Runtime() : nullptr;
}

// service로 받지 못하는 까닭이다(f2b-D2 — 받으면 null).
const char* ServiceRefusal(const ScriptServiceClass& entry) noexcept {
    if ((entry.lifecycleHooks & ExternalLifecycleHookBit(ExternalLifecycleHook::LateTick)) != 0) {
        return "LateTick is not supported on a WorldService yet";
    }

    return entry.tickDefaults ? "@tick arguments are not supported on a WorldService yet" : nullptr;
}

} // namespace

namespace detail {

const char* ServiceHookName(ExternalLifecycleHook hook) noexcept {
    switch (hook) {
    case ExternalLifecycleHook::Awake:
        return "Awake";
    case ExternalLifecycleHook::Enable:
        return "Enable";
    case ExternalLifecycleHook::Start:
        return "Start";
    case ExternalLifecycleHook::Tick:
        return "Tick";
    case ExternalLifecycleHook::FixedTick:
        return "FixedTick";
    case ExternalLifecycleHook::LateTick:
        return "LateTick";
    case ExternalLifecycleHook::Disable:
        return "Disable";
    case ExternalLifecycleHook::Destroy:
        return "Destroy";
    case ExternalLifecycleHook::Construct:
        return "Construct";
    case ExternalLifecycleHook::Count:
        break;
    }

    return "Unknown";
}

// service 수명 진입의 인자다(f2b-D5 — World의 Actor 수명 진입과 같은 판정: 디버그 단일 스텝
// 프레임은 pause가 아니다).
ExternalLifecycleCall ServiceCall(const World& world, ExternalLifecycleHook hook) noexcept {
    ExternalLifecycleCall call;
    call.hook = hook;
    call.paused = world.IsFramePaused();
    call.phase = static_cast<uint8>(TickPhase::PrePhysics);
    call.frameIndex = world.LastStep().frameIndex;
    return call;
}

} // namespace detail

ScriptWorldSubsystem::ScriptWorldSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), services_(allocator), systems_(allocator), scriptObjects_(allocator),
      scriptObjectIndex_(allocator), deferredDestroys_(allocator), physicsQueue_(allocator),
      physicsBatch_(allocator), physicsTargets_(allocator) {
}

ScriptWorldSubsystem::~ScriptWorldSubsystem() = default;

WorldSubsystemType ScriptWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ScriptWorldSubsystem>();
    type.name = "Script";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ScriptWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WantsScripts;
    return type;
}

Result<void> ScriptWorldSubsystem::Initialize(World& world) noexcept {
    auto* session =
        static_cast<ScriptSession*>(world.FindOuterSubsystem(SubsystemKeyOf<ScriptSession>()));
    if (session == nullptr) {
        Log::Error(LogScriptWorld,
                   "World {World} has the script service but its outer subsystems give no script "
                   "session",
                   world.Name());
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 레벨 편집 World는 편집 모드다(35장 32.104절 f3-D10·f3-D11).
    const bool editing = world.Kind() == WorldKind::Editor;
    StringBuilder<256> reason(allocator_);
    if (auto bound = session->BindWorld(world, reason); !bound) {
        // 편집 World는 스크립트 없이 연다(f3-D11 — 레벨을 열어야 스크립트를 고친다). 등록되지
        // 않은 Sparks 형의 Actor는 레벨 읽기가 건너뛰고 패키지를 읽기 전용으로 연다(LP9).
        if (editing) {
            Log::Error(LogScriptWorld,
                       "The level editor World {World} opens without Sparks scripts ({Error}): "
                       "{Reason}",
                       world.Name(), ErrorCodeName(bound.Error()), reason.View());
            // 다시 묶기 실패면 runtime이 남아 형이 등록돼 있다: 닫아서 내린다(32.105절 — 레벨
            // 읽기가 그 Actor를 LP9로 건너뛰게). 모듈 목록은 남고 다음 묶기가 새 runtime에
            // 처음부터 등록한다.
            if (session->Runtime() != nullptr && session->BoundWorld() == nullptr) {
                if (auto closed = session->Close(); !closed) {
                    Log::Error(LogScriptWorld,
                               "The Sparks classes of World {World} stay registered after a "
                               "failed bind ({Error}); their actors cannot be created",
                               world.Name(), ErrorCodeName(closed.Error()));
                }
            }

            return Result<void>::Success();
        }

        Log::Error(LogScriptWorld,
                   "World {World} could not bind its script session ({Error}): {Reason}",
                   world.Name(), ErrorCodeName(bound.Error()), reason.View());
        return bound;
    }

    // 창은 정리 단계에서 닫히므로 찾은 session을 둔다.
    session_ = session;
    world_ = &world;
    systemsClosed_ = false;
    pendingReported_ = false;
    servicesStale_ = false;
    // 편집 모드는 session이 묶을 때 World 종류로 이미 정했다(32.106절).
    // revision 관찰자는 편집 World에도 둔다(R2 제자리 교체 — f3-D10).
    session->Runtime()->SetRevisionObserver(&OnRevision, this);
    if (!editing) {
        // service handle을 가로채는 관찰자다(f2b-D4 — service Awake·Enable보다 먼저 둔다).
        session->Runtime()->SetStartObserver(&OnStartDone, this);
        session->Runtime()->SetTickStateObserver(&OnTickState, this);
        // 물리 통지 관찰자다(f3-D5 — 레벨 Actor의 시작 겹침도 받게 자리보다 먼저 둔다).
        physicsQueue_.Clear();
        world.SetExternalPhysicsObserver(&OnPhysicsNotice, this);
    }
    // `World` 문맥 객체(19.1절 f1-D3): 레벨 Actor의 Awake·Enable이 맺는 `on World.X` 연결이
    // 처음부터 원천을 찾도록 자리보다 먼저 둔다.
    auto made = world.Objects().NewObject<ScriptWorldContext>(world.Access(),
                                                              ObjectTypeIdOf<ScriptWorldContext>());
    Result<void> placed = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    if (made) {
        context_ = Move(made.Value());
        // 방금 만들어 root로 쥔 객체라 빌리기는 실패하지 않는다.
        static_cast<void>(world.With<ScriptWorldContext>(
            context_.Handle(),
            [this](ScriptWorldContext& context) noexcept { context.host = this; }));
        placed = session->Runtime()->Host().SetContext(ScriptContextKind::World, context_.Handle());
    }

    // `World.Audio` 객체(26장 30.1절 f-D1)는 문맥 객체의 강한 참조로 산다.
    StringView failed = "World";
    if (placed) {
        failed = "World.Audio";
        placed = PlaceAudio(world);
    }

    // `World.Rendering` 객체(RenderTargetTexture 13장)도 같은 자리·같은 수명이다.
    if (placed) {
        failed = "World.Rendering";
        placed = PlaceRendering(world);
    }

    // `World.Physics` 객체(27장 31.1절 i-D1)도 같은 자리·같은 수명이다.
    if (placed) {
        failed = "World.Physics";
        placed = PlacePhysics(world);
    }

    // `Input` 문맥 객체(20장 24.13절 c4b-D1)도 같은 자리·같은 수명이다.
    if (placed) {
        failed = "Input";
        auto input = world.Objects().NewObject<ScriptInputSystem>(
            world.Access(), ObjectTypeIdOf<ScriptInputSystem>());
        placed = input ? Result<void>::Success() : Result<void>::Failure(input.Error());
        if (input) {
            inputContext_ = Move(input.Value());
            placed = session->Runtime()->Host().SetContext(ScriptContextKind::Input,
                                                           inputContext_.Handle());
        }
    }

    if (!placed) {
        Log::Error(LogScriptWorld,
                   "World {World} could not create its '{Context}' script context ({Error}); the "
                   "session stays bound until EndWorld",
                   world.Name(), failed, ErrorCodeName(placed.Error()));
        Unwind(world);
        return placed;
    }

    // 편집 World에는 WorldService·스크립트 단계가 없다(f3-D10 — 수명 hook·Tick이 돌지 않는다).
    // 문맥 객체는 둔다(초기화자가 부르는 World host 함수의 문맥).
    if (editing) {
        return Result<void>::Success();
    }

    // WorldService(19.5절 f2b-D2·D3): 문맥 뒤(service가 `World`를 읽는다), 자리 앞.
    if (auto created = CreateServices(world); !created) {
        Unwind(world);
        return created;
    }

    constexpr EngineStageFunction Functions[] = {&RunInput, &RunStarted, &RunFixedResume,
                                                 &RunResume, &RunFrameEnd};
    static_assert(sizeof(Functions) / sizeof(Functions[0]) ==
                  sizeof(ScriptStages) / sizeof(ScriptStages[0]));
    for (usize index = 0; index < sizeof(ScriptStages) / sizeof(ScriptStages[0]); ++index) {
        if (auto staged = world.SetEngineStage(ScriptStages[index], Functions[index], this);
            !staged) {
            for (usize set = 0; set < index; ++set) {
                world.ClearEngineStage(ScriptStages[set]);
            }

            Log::Error(LogScriptWorld,
                       "World {World} could not take a script engine stage ({Error}); the "
                       "session stays bound until EndWorld",
                       world.Name(), ErrorCodeName(staged.Error()));
            Unwind(world);
            return staged;
        }
    }

    // 스크립트 객체 host(46장 33.12절 so-D3): 자리까지 잡은 뒤 꽂는다(편집 World는 없다).
    if (auto hosted = world.SetScriptObjectHost(this); !hosted) {
        Log::Error(LogScriptWorld,
                   "World {World} already has another script object host ({Error}); the session "
                   "stays bound until EndWorld",
                   world.Name(), ErrorCodeName(hosted.Error()));
        ClearStages(world);
        Unwind(world);
        return hosted;
    }

    session->SetEntryEndWork(&ApplyDeferredDestroys, this);
    return Result<void>::Success();
}

void ScriptWorldSubsystem::ClearStages(World& world) noexcept {
    for (EngineStage stage : ScriptStages) {
        world.ClearEngineStage(stage);
    }
}

void ScriptWorldSubsystem::ReleaseContext() noexcept {
    ReleaseSystems();
    if (ScriptRuntime* runtime = session_ != nullptr ? session_->Runtime() : nullptr;
        runtime != nullptr) {
        // null은 늘 받는다(Registry 검사 없음).
        static_cast<void>(runtime->Host().SetContext(ScriptContextKind::World, ObjectHandle{}));
        static_cast<void>(runtime->Host().SetContext(ScriptContextKind::Input, ObjectHandle{}));
    }

    // 놓은 뒤의 `World.Physics` 호출은 World에 닿지 않는다(i-D1 — 없음과 Warning).
    if (world_ != nullptr && physics_.IsValid()) {
        auto physics = world_->Objects().ResolveForWrite<ScriptPhysicsSystem>(world_->Access(),
                                                                              physics_.Handle());
        if (physics) {
            if (auto pointer = physics.Value().Get(); pointer) {
                pointer.Value()->world = nullptr;
            }
        }
    }

    context_.Reset();
    inputContext_.Reset();
    physics_.Reset();
}

void ScriptWorldSubsystem::Unwind(World& world) noexcept {
    EndServices(world);
    EndScriptObjects(world);
    ReleaseContext();
    if (ScriptRuntime* runtime = session_ != nullptr ? session_->Runtime() : nullptr;
        runtime != nullptr) {
        // 뒤의 GC 회수 중 관찰자가 이 subsystem·World를 부르지 않게 뗀다(runtime은 EndWorld가
        // 놓는다).
        runtime->SetStartObserver(nullptr, nullptr);
        runtime->SetStartBeginObserver(nullptr, nullptr);
        runtime->SetTickStateObserver(nullptr, nullptr);
        runtime->SetRevisionObserver(nullptr, nullptr);
        // 스크립트 hook이 모두 끝났다: bridge가 쥔 객체 루트를 Registry 종료 전에 놓는다.
        runtime->NotifyWorldEnding();
    }

    world.SetExternalPhysicsObserver(nullptr, nullptr);
    physicsQueue_.Clear();
    physicsBatch_.Clear();
    session_ = nullptr;
    world_ = nullptr;
}

Result<void> ScriptWorldSubsystem::CreateServices(World& world) noexcept {
    Array<ScriptServiceClass> classes(allocator_);
    if (auto listed = session_->Runtime()->ServiceClasses(classes); !listed) {
        Log::Error(LogScriptWorld,
                   "World {World} could not list its Sparks world services ({Error})", world.Name(),
                   ErrorCodeName(listed.Error()));
        return listed;
    }

    // 만들기 전에 모두 본다(f2b-D2): 하나라도 받지 못하면 아무것도 만들지 않는다.
    for (const ScriptServiceClass& entry : classes) {
        if (const char* refused = ServiceRefusal(entry); refused != nullptr) {
            Log::Error(LogScriptWorld,
                       "World {World} cannot host Sparks world service {Service}: {Reason}",
                       world.Name(), entry.name, refused);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    if (auto reserved = services_.TryReserve(classes.Size()); !reserved) {
        Log::Error(LogScriptWorld,
                   "World {World} could not reserve its Sparks world services ({Error})",
                   world.Name(), ErrorCodeName(reserved.Error()));
        return reserved;
    }

    for (const ScriptServiceClass& entry : classes) {
        // 앞 World가 내리지 못한 모듈이다. 새 World에 만들지 않아야 이번에는 내려간다.
        if (IsClosing(entry.type)) {
            continue;
        }

        if (auto created = CreateService(world, entry); !created) {
            return created;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptWorldSubsystem::CreateService(World& world,
                                                 const ScriptServiceClass& entry) noexcept {
    const ObjectAccessContext access = world.Access();
    auto made = world.Objects().NewObject<WorldService>(access, entry.type);
    if (!made) {
        Log::Error(LogScriptWorld,
                   "World {World} could not create Sparks world service {Service} ({Error})",
                   world.Name(), entry.name, ErrorCodeName(made.Error()));
        return Result<void>::Failure(made.Error());
    }

    ServiceState state;
    state.object = made.Value().Handle();
    state.name = entry.name;
    state.hooks = entry.lifecycleHooks;
    // 목록에 넣기 전의 실패다: 붙은 instance가 GC까지 남지 않게 객체를 바로 끝낸다.
    const auto discard = [&](ErrorCode error) noexcept {
        static_cast<void>(world.Objects().RequestDestroy(access, state.object));
        return Result<void>::Failure(error);
    };
    {
        auto borrowed = world.Objects().Resolve<WorldService>(access, state.object);
        auto pointer =
            borrowed ? borrowed.Value().Get() : Result<WorldService*>::Failure(borrowed.Error());
        if (pointer) {
            // 함수표는 타입 레코드에 있고 그 타입의 객체가 사는 동안 해제되지 않는다.
            const TypeLease type = pointer.Value()->GetType();
            state.ops = &type.Ops().externalInstance;
        }
    }

    if (state.ops == nullptr || state.ops->lifecycle == nullptr) {
        Log::Error(LogScriptWorld,
                   "World {World} created Sparks world service {Service} but could not reach its "
                   "script lifecycle",
                   world.Name(), entry.name);
        return discard(ErrorCode::InvalidArgument);
    }

    // `@cvar` 필드는 Awake 전에 World 범위 값을 받는다(21-EI5d 25.9절 d4-D4).
    if (auto mirrored = session_->MirrorCVarFields(state.object, entry.type); !mirrored) {
        Log::Error(LogScriptWorld,
                   "World {World} could not mirror the CVar fields of Sparks world service "
                   "{Service} ({Error})",
                   world.Name(), entry.name, ErrorCodeName(mirrored.Error()));
        return discard(mirrored.Error());
    }

    if (auto held = HoldService(world, state.object, entry.type); !held) {
        Log::Error(LogScriptWorld,
                   "World {World} could not keep Sparks world service {Service} in its context "
                   "({Error})",
                   world.Name(), entry.name, ErrorCodeName(held.Error()));
        return discard(held.Error());
    }

    // 문맥 배열이 쥔다. 목록에 먼저 넣는다(생성 hook이 실패해도 되돌림이 끝낸다).
    made.Value().Reset();
    if (auto pushed = services_.TryPushBack(state); !pushed) {
        platform::Fatal("ScriptWorldSubsystem lost the reserved world service slot");
    }

    ExternalLifecycleCall awake = detail::ServiceCall(world, ExternalLifecycleHook::Awake);
    awake.fresh = true;
    awake.spawning = true;
    ExternalLifecycleCall enable = detail::ServiceCall(world, ExternalLifecycleHook::Enable);
    enable.spawning = true;
    for (const ExternalLifecycleCall& call : {awake, enable}) {
        // 생성 hook의 fault·오류는 그 생성의 실패다(SL 5.1절 SD43 — instance는 이미 떼어졌다).
        auto ran = RunServiceHook(world, services_[services_.Size() - 1], call);
        if (!ran || ran.Value() == ExternalLifecycleOutcome::Faulted) {
            Log::Error(LogScriptWorld,
                       "World {World} could not create Sparks world service {Service}: its {Hook} "
                       "hook {Outcome}",
                       world.Name(), entry.name, detail::ServiceHookName(call.hook),
                       ran ? "faulted" : ErrorCodeName(ran.Error()));
            return Result<void>::Failure(ran ? ErrorCode::DependencyFailed : ran.Error());
        }
    }

    services_[services_.Size() - 1].enabled = true;
    return Result<void>::Success();
}

void ScriptWorldSubsystem::AddMissingServices(World& world) noexcept {
    servicesStale_ = false;
    Array<ScriptServiceClass> classes(allocator_);
    if (auto listed = session_->Runtime()->ServiceClasses(classes); !listed) {
        Log::Error(LogScriptWorld,
                   "World {World} could not list its Sparks world services after a reload "
                   "({Error}); services that the reload added do not run",
                   world.Name(), ErrorCodeName(listed.Error()));
        return;
    }

    for (const ScriptServiceClass& entry : classes) {
        // 모듈을 내리는 중이면 만들지 못한다.
        if (HasService(world, entry.type) || IsClosing(entry.type)) {
            continue;
        }

        if (const char* refused = ServiceRefusal(entry); refused != nullptr) {
            Log::Error(LogScriptWorld,
                       "World {World} cannot host Sparks world service {Service}: {Reason}",
                       world.Name(), entry.name, refused);
            continue;
        }

        if (auto reserved = services_.TryReserve(services_.Size() + 1); !reserved) {
            Log::Error(LogScriptWorld,
                       "World {World} could not reserve Sparks world service {Service} ({Error})",
                       world.Name(), entry.name, ErrorCodeName(reserved.Error()));
            continue;
        }

        const usize before = services_.Size();
        if (!CreateService(world, entry) && services_.Size() > before) {
            const ObjectHandle failed = services_[before].object;
            EndServices(world, Span<const ObjectHandle>(&failed, 1));
        }
    }
}

bool ScriptWorldSubsystem::IsClosing(TypeId type) const noexcept {
    const ScriptRuntime& runtime = *session_->Runtime();
    return runtime.ModuleStanding(runtime.ClassModule(type)) == ScriptModuleStanding::Closing;
}

bool ScriptWorldSubsystem::HasService(World& world, TypeId type) noexcept {
    const ObjectAccessContext access = world.Access();
    auto owner = world.Objects().Resolve<ScriptWorldContext>(access, context_.Handle());
    auto pointer =
        owner ? owner.Value().Get() : Result<ScriptWorldContext*>::Failure(owner.Error());
    if (!pointer) {
        return false;
    }

    for (const TypeId held : pointer.Value()->serviceTypes) {
        if (held == type) {
            return true;
        }
    }

    return false;
}

Result<void> ScriptWorldSubsystem::PlaceAudio(World& world) noexcept {
    const ObjectAccessContext access = world.Access();
    auto audio =
        world.Objects().NewObject<ScriptAudioSystem>(access, ObjectTypeIdOf<ScriptAudioSystem>());
    if (!audio) {
        return Result<void>::Failure(audio.Error());
    }

    auto owner = world.Objects().ResolveForWrite<ScriptWorldContext>(access, context_.Handle());
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto pointer = owner.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    // 참조를 넣으면 RootRef(audio)를 놓아도 문맥 객체가 쥔다.
    return world.Objects().SetReference(access, context_.Handle(), pointer.Value()->audio,
                                        audio.Value().Handle());
}

Result<void> ScriptWorldSubsystem::PlaceRendering(World& world) noexcept {
    const ObjectAccessContext access = world.Access();
    auto rendering = world.Objects().NewObject<ScriptRenderingSystem>(
        access, ObjectTypeIdOf<ScriptRenderingSystem>());
    if (!rendering) {
        return Result<void>::Failure(rendering.Error());
    }

    auto owner = world.Objects().ResolveForWrite<ScriptWorldContext>(access, context_.Handle());
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto pointer = owner.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return world.Objects().SetReference(access, context_.Handle(), pointer.Value()->rendering,
                                        rendering.Value().Handle());
}

Result<void> ScriptWorldSubsystem::PlacePhysics(World& world) noexcept {
    const ObjectAccessContext access = world.Access();
    auto made = world.Objects().NewObject<ScriptPhysicsSystem>(
        access, ObjectTypeIdOf<ScriptPhysicsSystem>());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    physics_ = Move(made.Value());
    auto physics = world.Objects().ResolveForWrite<ScriptPhysicsSystem>(access, physics_.Handle());
    if (!physics) {
        return Result<void>::Failure(physics.Error());
    }

    auto system = physics.Value().Get();
    if (!system) {
        return Result<void>::Failure(system.Error());
    }

    system.Value()->world = &world;
    auto owner = world.Objects().ResolveForWrite<ScriptWorldContext>(access, context_.Handle());
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto pointer = owner.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return world.Objects().SetReference(access, context_.Handle(), pointer.Value()->physics,
                                        physics_.Handle());
}

Result<void> ScriptWorldSubsystem::HoldService(World& world, ObjectHandle object,
                                               TypeId type) noexcept {
    const ObjectAccessContext access = world.Access();
    auto owner = world.Objects().ResolveForWrite<ScriptWorldContext>(access, context_.Handle());
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto pointer = owner.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    // 클래스 표를 먼저 늘리고, 참조를 넣지 못하면 되돌린다(두 배열은 같은 길이다).
    ScriptWorldContext& context = *pointer.Value();
    if (auto pushed = context.serviceTypes.TryPushBack(type); !pushed) {
        return Result<void>::Failure(pushed.Error());
    }

    auto added = world.Objects().AddReference(access, context_.Handle(), context.services, object);
    if (!added) {
        // 방금 넣은 원소라 꺼내기는 실패하지 않는다.
        static_cast<void>(context.serviceTypes.TryPopBack());
    }

    return added;
}

Result<ExternalLifecycleOutcome>
ScriptWorldSubsystem::RunServiceHook(World& world, const ServiceState& state,
                                     const ExternalLifecycleCall& call) noexcept {
    if ((state.hooks & ExternalLifecycleHookBit(call.hook)) == 0) {
        return Result<ExternalLifecycleOutcome>::Success(ExternalLifecycleOutcome::Done);
    }

    // Borrow 밖에서 부른다(hook이 Registry·엔진 API를 부를 수 있다 — World 통로와 같다).
    auto ran = state.ops->lifecycle(*state.ops, state.object, call);
    if (!ran) {
        Log::Warning(LogScriptWorld,
                     "World {World} Sparks world service {Service} could not run its {Hook} hook "
                     "({Error})",
                     world.Name(), state.name, detail::ServiceHookName(call.hook),
                     ErrorCodeName(ran.Error()));
    }

    return ran;
}

void ScriptWorldSubsystem::StartServices(World& world) noexcept {
    for (ServiceState& state : services_) {
        if (!state.enabled || state.startAsked) {
            continue;
        }

        state.startAsked = true;
        if ((state.hooks & ExternalLifecycleHookBit(ExternalLifecycleHook::Start)) == 0) {
            state.started = true;
            continue;
        }

        // 기반 오류는 끝난 것으로 본다(World 통로와 같다 — 보류 없음). Pending은 관찰자가 푼다.
        auto ran =
            RunServiceHook(world, state, detail::ServiceCall(world, ExternalLifecycleHook::Start));
        if (!ran || ran.Value() != ExternalLifecycleOutcome::Pending) {
            state.started = true;
        }
    }
}

void ScriptWorldSubsystem::TickServices(World& world, ExternalLifecycleHook hook,
                                        const TickContext& context) noexcept {
    ExternalLifecycleCall call = detail::ServiceCall(world, hook);
    call.deltaSeconds = context.deltaSeconds;
    call.phase = static_cast<uint8>(context.phase);
    call.frameIndex = context.frameIndex;
    call.paused = context.paused;
    for (const ServiceState& state : services_) {
        if (state.started && state.enabled) {
            // 오류는 RunServiceHook이 알렸다. fault는 VM이 그 instance의 Tick 계열을 멈췄다.
            static_cast<void>(RunServiceHook(world, state, call));
        }
    }
}

void ScriptWorldSubsystem::EndServices(World& world, Span<const ObjectHandle> only) noexcept {
    const auto chosen = [&](const ServiceState& state) noexcept {
        for (const ObjectHandle object : only) {
            if (object == state.object) {
                return true;
            }
        }

        return false;
    };
    for (usize at = services_.Size(); at > 0; --at) {
        ServiceState& state = services_[at - 1];
        if (state.enabled && chosen(state)) {
            state.enabled = false;
            static_cast<void>(RunServiceHook(
                world, state, detail::ServiceCall(world, ExternalLifecycleHook::Disable)));
        }
    }

    const ObjectAccessContext access = world.Access();
    ExternalLifecycleCall destroy = detail::ServiceCall(world, ExternalLifecycleHook::Destroy);
    destroy.endReason = ExternalEndReason::Destroyed;
    for (usize at = services_.Size(); at > 0; --at) {
        if (!chosen(services_[at - 1])) {
            continue;
        }

        static_cast<void>(RunServiceHook(world, services_[at - 1], destroy));
        // 문맥 배열은 이 목록과 같은 순서다. 뒤 원소를 당겨 순서를 지킨다.
        auto owner = world.Objects().ResolveForWrite<ScriptWorldContext>(access, context_.Handle());
        auto pointer =
            owner ? owner.Value().Get() : Result<ScriptWorldContext*>::Failure(owner.Error());
        auto removed = pointer ? world.Objects().RemoveReferenceAt(
                                     access, context_.Handle(), pointer.Value()->services, at - 1)
                               : Result<void>::Failure(pointer.Error());
        if (!removed) {
            // 목록에서도 빼지 않는다: 두 목록의 순서가 어긋나지 않고, 끝낸 service는 꺼져 있다.
            Log::Error(LogScriptWorld,
                       "World {World} could not take ended Sparks world service {Service} out of "
                       "its context ({Error})",
                       world.Name(), services_[at - 1].name, ErrorCodeName(removed.Error()));
            continue;
        }

        static_cast<void>(pointer.Value()->serviceTypes.TryRemoveAt(at - 1));
        static_cast<void>(services_.TryRemoveAt(at - 1));
    }
}

void ScriptWorldSubsystem::EndServices(World& world) noexcept {
    if (services_.IsEmpty()) {
        return;
    }

    // 모두 끈 뒤 모두 정리한다(역순 — 다른 service의 Destroy가 끈 service를 본다).
    for (usize at = services_.Size(); at > 0; --at) {
        ServiceState& state = services_[at - 1];
        if (state.enabled) {
            state.enabled = false;
            static_cast<void>(RunServiceHook(
                world, state, detail::ServiceCall(world, ExternalLifecycleHook::Disable)));
        }
    }

    // subsystem은 EndPlay 이유를 받지 않는다(f2b-D7).
    ExternalLifecycleCall destroy = detail::ServiceCall(world, ExternalLifecycleHook::Destroy);
    destroy.endReason = world.Kind() == WorldKind::Tryout ? ExternalEndReason::TryoutEnded
                                                          : ExternalEndReason::Quit;
    for (usize at = services_.Size(); at > 0; --at) {
        // Destroy가 VM instance를 뗀다(생성이 실패해 이미 떼어진 instance는 할 일이 없다).
        static_cast<void>(RunServiceHook(world, services_[at - 1], destroy));
    }

    services_.Clear();
    if (!context_.IsValid()) {
        return;
    }

    // 문맥 배열을 비운다: instance는 GC가 회수한다.
    const ObjectAccessContext access = world.Access();
    auto owner = world.Objects().ResolveForWrite<ScriptWorldContext>(access, context_.Handle());
    auto pointer =
        owner ? owner.Value().Get() : Result<ScriptWorldContext*>::Failure(owner.Error());
    if (pointer) {
        pointer.Value()->serviceTypes.Clear();
    }

    auto cleared = pointer ? world.Objects().ClearReferences(access, context_.Handle(),
                                                             pointer.Value()->services)
                           : Result<void>::Failure(pointer.Error());
    if (!cleared) {
        Log::Error(LogScriptWorld,
                   "World {World} could not clear its Sparks world service list ({Error}); the "
                   "ended services stay referenced until the context is released",
                   world.Name(), ErrorCodeName(cleared.Error()));
    }
}

ScriptWorldSubsystem::ServiceState*
ScriptWorldSubsystem::FindService(ObjectHandle handle) noexcept {
    for (ServiceState& state : services_) {
        if (state.object == handle) {
            return &state;
        }
    }

    return nullptr;
}

void ScriptWorldSubsystem::OnStartDone(void* user, ObjectHandle handle) noexcept {
    auto* self = static_cast<ScriptWorldSubsystem*>(user);
    if (ServiceState* state = self->FindService(handle); state != nullptr) {
        state->started = true;
        return;
    }

    ScriptSession::OnStartCompleted(self->world_, handle);
}

void ScriptWorldSubsystem::OnTickState(void* user, ObjectHandle handle, bool stopped) noexcept {
    auto* self = static_cast<ScriptWorldSubsystem*>(user);
    // service는 할 일이 없다: VM이 그 instance의 Tick 계열을 건너뛰고 되살린다(f2b-D4).
    if (self->FindService(handle) != nullptr) {
        return;
    }

    ScriptSession::OnTickState(self->world_, handle, stopped);
}

void ScriptWorldSubsystem::OnRevision(void* user, ObjectHandle handle,
                                      const ExternalTickDefaults& previous) noexcept {
    auto* self = static_cast<ScriptWorldSubsystem*>(user);
    ServiceState* state = self->FindService(handle);
    if (state == nullptr && self->FindScriptObject(handle) != nullptr) {
        // 스크립트 객체는 함수표를 캐시하지 않는다(so-D8): 이 host가 부르지 않는 hook만 알린다.
        World& world = *self->world_;
        auto borrowed = world.Objects().Resolve<Object>(world.Access(), handle);
        auto pointer =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        if (pointer) {
            const TypeLease type = pointer.Value()->GetType();
            const RuntimeExternalInstanceOps& ops = type.Ops().externalInstance;
            if ((ops.lifecycleHooks & detail::UnrunScriptObjectHooks) != 0 ||
                ops.tickDefaults.set != 0) {
                const TypeSchema& schema = type.Schema();
                Log::Error(LogScriptWorld,
                           "World {World} script object {Class}: its new class revision declares "
                           "Start or tick hooks or @tick arguments, which a script object host "
                           "does not run; they are ignored",
                           world.Name(), StringView(schema.name.Data(), schema.name.Size()));
            }
        }

        return;
    }

    if (state == nullptr) {
        ScriptSession::OnRevision(self->world_, handle, previous);
        return;
    }

    // 캐시한 함수표·이름은 옛 revision 레코드의 것이라 그 revision이 회수되면 쓸 수 없다(b2-D5).
    World& world = *self->world_;
    const ObjectAccessContext access = world.Access();
    auto borrowed = world.Objects().Resolve<WorldService>(access, handle);
    auto pointer =
        borrowed ? borrowed.Value().Get() : Result<WorldService*>::Failure(borrowed.Error());
    if (!pointer) {
        // 함수표를 다시 읽지 못한 service는 더 부르지 않는다(옛 함수표는 곧 회수된다).
        Log::Error(LogScriptWorld,
                   "World {World} Sparks world service {Service} could not read its new class "
                   "revision ({Error}); its hooks no longer run",
                   world.Name(), state->name, ErrorCodeName(pointer.Error()));
        state->hooks = 0;
        state->ops = nullptr;
        state->name = StringView();
        return;
    }

    // 함수표는 타입 레코드에 있고 그 타입의 객체가 사는 동안 해제되지 않는다.
    const TypeLease type = pointer.Value()->GetType();
    const RuntimeExternalInstanceOps& ops = type.Ops().externalInstance;
    const TypeSchema& schema = type.Schema();
    state->name = StringView(schema.name.Data(), schema.name.Size());
    state->ops = &ops;
    uint32 hooks = ops.lifecycle != nullptr ? ops.lifecycleHooks : 0u;
    const uint32 late = ExternalLifecycleHookBit(ExternalLifecycleHook::LateTick);
    if ((hooks & late) != 0 || ops.tickDefaults.set != 0) {
        // 생성 검사(f2b-D2)가 거부하는 선언이다. reload는 이미 적용됐으므로 그것만 무시한다.
        Log::Error(LogScriptWorld,
                   "World {World} Sparks world service {Service}: its new class revision declares "
                   "LateTick or @tick arguments, which a WorldService does not support yet; they "
                   "are ignored",
                   world.Name(), state->name);
        hooks &= ~late;
    }

    state->hooks = hooks;
}

void ScriptWorldSubsystem::OnWorldBeginPlay(World& world) noexcept {
    // service Start는 gameStarted 발행 앞이다(f2b-D5).
    StartServices(world);
    if (!context_.IsValid()) {
        return;
    }

    const ObjectAccessContext access = world.Access();
    auto borrow = world.Objects().Resolve<ScriptWorldContext>(access, context_.Handle());
    if (!borrow || !borrow.Value().Get()) {
        Log::Error(LogScriptWorld,
                   "World {World} could not reach its 'World' script context to publish "
                   "GameStarted",
                   world.Name());
        return;
    }

    borrow.Value().Get().Value()->gameStarted.Broadcast(
        EventContext{world.Objects(), access, context_.Handle()});
}

void ScriptWorldSubsystem::OnWorldEndPlay(World& world) noexcept {
    EndServices(world);
    EndScriptObjects(world);
}

void ScriptWorldSubsystem::Deinitialize(World& world) noexcept {
    if (session_ == nullptr) {
        return;
    }

    ClearStages(world);
    // BeginPlay 없이 끝나면 service가 남아 있다(f2b-D7).
    Unwind(world);
}

void ScriptWorldSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    TickServices(world, ExternalLifecycleHook::Tick, context);
}

Result<void> ScriptWorldSubsystem::RunInput(World& world, const TickContext& context,
                                            void* user) noexcept {
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 프레임 경계(재개 단계 앞 NextTick이 다음 프레임에 풀리게 — SL 6.1절) → 1 입력 batch(이월 항목
    // 전달 — 입력 이벤트는 EI5) → 미룬 Start(시작 처리 앞).
    if (auto begun = runtime->BeginFrame(); !begun) {
        return begun;
    }

    if (auto opened = runtime->OpenStage(); !opened) {
        return opened;
    }

    auto started = runtime->RunWantedStarts(context.paused);
    // 앞 프레임 끝의 reload가 더한 service다. 시작 처리 앞이라 이번 프레임에 시작하는 Actor가 본다.
    if (auto* self = static_cast<ScriptWorldSubsystem*>(user); self->servicesStale_) {
        self->AddMissingServices(world);
        if (world.State() == WorldState::Playing) {
            self->StartServices(world);
        }
    }

    return started;
}

Result<void> ScriptWorldSubsystem::RunStarted(World& world, const TickContext& context,
                                              void* user) noexcept {
    static_cast<void>(world);
    static_cast<void>(context);
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto ran = runtime->RunWaitingRpcs();
    runtime->SettleStarts();
    return ran;
}

Result<void> ScriptWorldSubsystem::RunFixedResume(World& world, const TickContext& context,
                                                  void* user) noexcept {
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto stepped = runtime->FixedStep();
    runtime->SettleStarts();
    // service FixedTick은 재개 batch 뒤, 사용자 Fixed hook 앞이다(f2b-D6 — pause 중 없음).
    if (!context.paused) {
        static_cast<ScriptWorldSubsystem*>(user)->TickServices(
            world, ExternalLifecycleHook::FixedTick, context);
    }

    return stepped;
}

Result<void> ScriptWorldSubsystem::RunResume(World& world, const TickContext& context,
                                             void* user) noexcept {
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // bridge가 기다리던 엔진 일을 끝낸다. 여기서 옮긴 Actor의 겹침도 아래 batch에 든다.
    runtime->NotifyResuming();
    // 물리 이벤트 batch → 재개(SL 5.4절 PostPhysics). pause 중에도 쌓인 통지를 전달한다.
    static_cast<ScriptWorldSubsystem*>(user)->DeliverPhysics(world, *runtime);
    // 여기서 발행한 event를 아래의 재개가 전달한다(15-EI3f 19.16절).
    static_cast<ScriptWorldSubsystem*>(user)->RunSystemFrames(world);
    // World 프레임마다 정확히 한 번이다(pause·Initialized 프레임 포함 — VM 프레임이 World Tick 수와
    // 같이 간다).
    auto advanced =
        runtime->Advance(context.deltaSeconds, context.unscaledDeltaSeconds, context.paused);
    runtime->SettleStarts();
    return advanced;
}

void ScriptWorldSubsystem::OnPhysicsNotice(void* user,
                                           const ExternalPhysicsNotice& notice) noexcept {
    auto* self = static_cast<ScriptWorldSubsystem*>(user);
    // hit(접촉이 이어지면 스텝마다)는 hook이 아니다: Collision은 접촉 쌍 시작·끝이다(f3-D6).
    if (notice.kind == ExternalPhysicsNoticeKind::Hit) {
        return;
    }

    if (auto pushed = self->physicsQueue_.TryPushBack(notice); !pushed) {
        Log::Error(LogScriptWorld,
                   "World {World} dropped a physics notice for the Sparks physics hooks ({Error})",
                   self->world_ != nullptr ? self->world_->Name() : StringView(),
                   ErrorCodeName(pushed.Error()));
    }
}

void ScriptWorldSubsystem::DeliverPhysics(World& world, ScriptRuntime& runtime) noexcept {
    if (physicsQueue_.IsEmpty()) {
        return;
    }

    // 떼어 낸다: 전달 중 생긴 통지는 다음 batch다(f3-D5). 두 칸의 저장소를 바꿔 재사용한다.
    Array<ExternalPhysicsNotice> taken(Move(physicsQueue_));
    physicsQueue_ = Move(physicsBatch_);
    physicsQueue_.Clear();
    physicsBatch_ = Move(taken);
    if (auto opened = runtime.OpenStage(); !opened) {
        Log::Warning(LogScriptWorld,
                     "World {World} could not open the Sparks physics event stage ({Error})",
                     world.Name(), ErrorCodeName(opened.Error()));
    }

    for (const ExternalPhysicsNotice& notice : physicsBatch_) {
        // admission: 자기 Actor가 죽었거나 파괴 대기면 전달하지 않는다(SL 4.3절).
        if (!world.GetActorState(notice.actor) || world.IsPendingDestroy(notice.actor)) {
            continue;
        }

        // 대상: Actor, 그다음 그 컴포넌트(추가 순 — 전달 앞 사본이다).
        physicsTargets_.Clear();
        auto count = world.GetComponents(notice.actor, Span<ObjectHandle>());
        if (!count || !physicsTargets_.TryResize(usize{count.Value()} + 1)) {
            Log::Error(LogScriptWorld,
                       "World {World} could not list the physics hook targets of an Actor",
                       world.Name());
            continue;
        }

        physicsTargets_[0] = notice.actor;
        static_cast<void>(world.GetComponents(
            notice.actor, Span<ObjectHandle>(physicsTargets_.Data() + 1, count.Value())));
        ScriptPhysicsHook hook = ScriptPhysicsHook::TriggerEnter;
        switch (notice.kind) {
        case ExternalPhysicsNoticeKind::OverlapBegin:
        case ExternalPhysicsNoticeKind::Hit:
            hook = ScriptPhysicsHook::TriggerEnter;
            break;
        case ExternalPhysicsNoticeKind::OverlapEnd:
            hook = ScriptPhysicsHook::TriggerExit;
            break;
        case ExternalPhysicsNoticeKind::ContactBegin:
            hook = ScriptPhysicsHook::CollisionEnter;
            break;
        case ExternalPhysicsNoticeKind::ContactEnd:
            hook = ScriptPhysicsHook::CollisionExit;
            break;
        }

        for (const ObjectHandle target : physicsTargets_) {
            if (target.IsNull()) {
                continue;
            }

            // Collision의 hit는 통지 값이다(끝은 기본값 — 접촉 끝에는 hit가 없다).
            auto ran = runtime.RunPhysicsHook(target, hook, notice.otherActor, notice.myComponent,
                                              &notice.hit, TypeIdOf<HitResult>());
            if (!ran) {
                Log::Warning(LogScriptWorld,
                             "World {World} could not run a Sparks physics hook ({Error})",
                             world.Name(), ErrorCodeName(ran.Error()));
            }
        }

        // Actor 물리 이벤트는 hook 다음이다(19.14절 f3e-D4): 그 사이 Actor가 죽었거나 파괴 대기면
        // 없다(스크립트의 RequestDestroy는 단계 끝 적용이라 이 이벤트는 간다).
        if (session_ == nullptr || !world.GetActorState(notice.actor) ||
            world.IsPendingDestroy(notice.actor)) {
            continue;
        }

        const bool collision =
            hook == ScriptPhysicsHook::CollisionEnter || hook == ScriptPhysicsHook::CollisionExit;
        const ObjectHandle objects[] = {notice.otherActor, notice.myComponent};
        auto emitted = runtime.EmitHostEvent(session_->ActorPhysicsEvent(hook), notice.actor,
                                             Span<const ObjectHandle>(objects, collision ? 1 : 2),
                                             collision ? &notice.hit : nullptr,
                                             collision ? TypeIdOf<HitResult>() : TypeId{});
        if (!emitted) {
            Log::Warning(LogScriptWorld,
                         "World {World} could not send a Sparks Actor physics event ({Error})",
                         world.Name(), ErrorCodeName(emitted.Error()));
        }
    }

    physicsBatch_.Clear();
}

Result<void> ScriptWorldSubsystem::RunFrameEnd(World& world, const TickContext&,
                                               void* user) noexcept {
    auto* self = static_cast<ScriptWorldSubsystem*>(user);
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // VM EndFrame은 부르지 않는다(EI3b2가 World 경로로 바꾼다). 지금은 요청을 내는 native가 없어
    // 남은 요청은 계약 위반이다 — 묶음마다 처음 한 번 알린다.
    const uint32 pending = runtime->Session().PendingRequests();
    if (pending != 0 && !self->pendingReported_) {
        self->pendingReported_ = true;
        Log::Error(LogScriptWorld,
                   "World {World} ended a frame with {Count} pending Sparks VM request(s); "
                   "nothing drains them yet (reported once per binding)",
                   world.Name(), pending);
    }

    // 시스템 bridge의 프레임 끝 정리(에셋 표시 회수 등 — ScriptRuntime 25장 29.5절 a1-D6).
    runtime->NotifyFrameEnd();
    // 기다리는 reload를 적용한다(28장 32.4절 a-D6 — 실패는 session의 LastReload·로그, 프레임은
    // 이어진다).
    if (self->session_ != nullptr && self->session_->ReloadPending()) {
        self->servicesStale_ = self->session_->ApplyPendingReload().IsOk() || self->servicesStale_;
    }

    return Result<void>::Success();
}

} // namespace rocks
