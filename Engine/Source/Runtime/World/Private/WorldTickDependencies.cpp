#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/DiagnosticText.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Platform/Clock.h>

namespace rocks {

namespace {

// Tick 순환 경고에 싣는 대상 표시("타입#slot")의 최대 byte 수다. 넘치면 잘린다.
constexpr usize MaxTickLabelBytes = 128;

// 선언 색인의 키는 slot × 이 값 + hook이다(주 hook 셋과 보조 항목 넷을 담는 3비트 — 15.6절).
constexpr uint64 TickHooksPerObject = 8;

// 주 hook이다(설정 변경·부착 간선이 도는 것 — 보조 항목은 자기 설정을 가진다).
constexpr TickHook AllTickHooks[] = {TickHook::Update, TickHook::Fixed, TickHook::Late};

// 선언을 지울 때 도는 모든 hook이다(보조 항목 포함).
constexpr TickHook EveryTickHook[] = {TickHook::Update,    TickHook::Fixed,     TickHook::Late,
                                      TickHook::Function0, TickHook::Function1, TickHook::Function2,
                                      TickHook::Function3};

// 보조 항목 hook의 번호다(IsTickFunctionHook인 hook만).
uint8 TickFunctionIndex(TickHook hook) noexcept {
    return static_cast<uint8>(static_cast<uint8>(hook) - static_cast<uint8>(TickHook::Function0));
}

uint8 HookIndex(TickHook hook) noexcept {
    return static_cast<uint8>(hook);
}

// 주 hook을 그 설정이 받는지다. 보조 항목 hook은 설정이 아니라 선언 비트로 본다(거짓).
bool HookWantedBy(TickHook hook, const TickSettings& settings) noexcept {
    switch (hook) {
    case TickHook::Fixed:
        return settings.fixedTick;
    case TickHook::Late:
        return settings.lateTick;
    case TickHook::Update:
        return settings.tick;
    case TickHook::Function0:
    case TickHook::Function1:
    case TickHook::Function2:
    case TickHook::Function3:
        break;
    }

    return false;
}

bool HasSource(uint8 sources, TickEdgeSource source) noexcept {
    return (sources & static_cast<uint8>(source)) != 0;
}

// 정의된 출처 하나인지다(0이나 여러 비트를 합친 값은 사용자 순환 거부를 우회할 수 있어 받지
// 않는다).
bool IsValidTickEdgeSource(TickEdgeSource source) noexcept {
    switch (source) {
    case TickEdgeSource::User:
    case TickEdgeSource::Attachment:
    case TickEdgeSource::Framework:
    case TickEdgeSource::Target:
    case TickEdgeSource::Timing:
        return true;
    }

    return false;
}

} // namespace

const char* EngineStageName(EngineStage stage) noexcept {
    switch (stage) {
    case EngineStage::PhysicsSimulate:
        return "PhysicsSimulate";
    case EngineStage::PhysicsResults:
        return "PhysicsResults";
    case EngineStage::SkeletalPhysicsFinalize:
        return "SkeletalPhysicsFinalize";
    case EngineStage::Timers:
        return "Timers";
    case EngineStage::TickableSubsystems:
        return "TickableSubsystems";
    case EngineStage::CameraUpdate:
        return "CameraUpdate";
    case EngineStage::ScriptInput:
        return "ScriptInput";
    case EngineStage::ScriptFixedResume:
        return "ScriptFixedResume";
    case EngineStage::ScriptResume:
        return "ScriptResume";
    case EngineStage::ScriptFrameEnd:
        return "ScriptFrameEnd";
    case EngineStage::CrowdUpdate:
        return "CrowdUpdate";
    case EngineStage::LevelStreaming:
        return "LevelStreaming";
    case EngineStage::NetReceive:
        return "NetReceive";
    case EngineStage::NetSend:
        return "NetSend";
    case EngineStage::NetStepBegin:
        return "NetStepBegin";
    case EngineStage::NetStarted:
        return "NetStarted";
    case EngineStage::ScriptStarted:
        return "ScriptStarted";
    case EngineStage::NetReconcile:
        return "NetReconcile";
    case EngineStage::NetInterpolate:
        return "NetInterpolate";
    case EngineStage::NetStepEnd:
        return "NetStepEnd";
    case EngineStage::StepSimulate:
        return "StepSimulate";
    case EngineStage::StepView:
        return "StepView";
    case EngineStage::Count:
        break;
    }

    return "Unknown";
}

// --- 대상 조회 ---

uint64 World::TickPointKey(const TickPoint& point) noexcept {
    return static_cast<uint64>(point.object.slot) * TickHooksPerObject + HookIndex(point.hook);
}

bool World::IsTickPointAlive(const TickPoint& point) const noexcept {
    if (FindActorRecord(point.object) != nullptr) {
        return true;
    }

    const ComponentRecord* entry = componentRecords_.Find(point.object.slot);
    return entry != nullptr && entry->component == point.object;
}

TickHandle World::RegisteredTick(const TickPoint& point) const noexcept {
    const uint8 hook = HookIndex(point.hook);
    const bool function = IsTickFunctionHook(point.hook);
    if (hook > static_cast<uint8>(TickHook::Function3)) {
        return {};
    }

    if (const ActorRecord* record = FindActorRecord(point.object); record != nullptr) {
        // Actor에는 보조 항목이 없다(15.6절).
        return function ? TickHandle{} : record->ticks[hook];
    }

    const ComponentRecord* entry = componentRecords_.Find(point.object.slot);
    if (entry != nullptr && entry->component == point.object) {
        return function ? entry->functions[TickFunctionIndex(point.hook)] : entry->ticks[hook];
    }

    return {};
}

Result<bool> World::IsTickPointDeclared(const TickPoint& point) noexcept {
    if (!IsTickFunctionHook(point.hook)) {
        auto settings = ReadTickSettings(point.object);
        if (!settings) {
            return Result<bool>::Failure(settings.Error());
        }

        return Result<bool>::Success(HookWantedBy(point.hook, settings.Value()));
    }

    // 보조 항목은 Component의 선언 비트다. Actor에는 보조 항목이 없다.
    if (FindActorRecord(point.object) != nullptr) {
        return Result<bool>::Success(false);
    }

    const ComponentRecord* entry = componentRecords_.Find(point.object.slot);
    if (entry == nullptr || entry->component != point.object) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const uint8 bit = static_cast<uint8>(1u << TickFunctionIndex(point.hook));
    return With<Component>(point.object, [bit](Component& component) noexcept {
        return (component.declaredTickFunctions_ & bit) != 0;
    });
}

bool World::IsTickTargetDestroying(ObjectHandle object) noexcept {
    if (const ActorRecord* record = FindActorRecord(object); record != nullptr) {
        return record->state == ActorState::PendingDestroy;
    }

    auto state = With<Component>(object, [](Component& component) noexcept {
        return component.state_ == ComponentState::PendingDestroy;
    });
    return state && state.Value();
}

Result<TickSettings> World::ReadTickSettings(ObjectHandle object) noexcept {
    if (const ActorRecord* record = FindActorRecord(object); record != nullptr) {
        // 설정 변경·의존 선언의 판정은 선언한 비트로 한다(Tick을 멈춘 객체도 설정은 받는다 — 등록만
        // 빠진다, EI3b2 D5).
        const uint16 hooks = record->externalHooks;
        return With<Actor>(object, [hooks](Actor& actor) noexcept {
            uint8 externalOnly = 0;
            return EffectiveTickSettings(hooks, actor.tickSettings_, externalOnly);
        });
    }

    const ComponentRecord* entry = componentRecords_.Find(object.slot);
    if (entry != nullptr && entry->component == object) {
        return With<Component>(object, [](Component& component) noexcept {
            uint8 externalOnly = 0;
            return EffectiveTickSettings(component.externalHooks_, component.tickSettings_,
                                         externalOnly);
        });
    }

    return Result<TickSettings>::Failure(ErrorCode::StaleHandle);
}

Result<void> World::WriteTickSetting(ObjectHandle object, TickSettingField field,
                                     const TickSettings& source) noexcept {
    // 등록은 호출자(실행 중 API)가 이미 고쳤다. 생성 setter로 필드를 쓰고(통지 지점 하나) Tick 다시
    // 등록 비트는 켜지 않는다. 편집이 미뤄 둔 다시 등록은 그대로
    // 둔다(Docs/Design/WorldEditing.ko.md 3.1절 3항).
    // source는 판정용 실효 설정이다 — EffectiveTickSettings는 hook 비트(tick·fixedTick·lateTick)만
    // 바꾸고 phase·priority·interval은 저장 값 그대로라 그 필드는 옮겨도 된다.
    auto write = [&](auto& value) noexcept {
        TickSettings stored = value.tickSettings_;
        switch (field) {
        case TickSettingField::Phase:
            stored.phase = source.phase;
            break;
        case TickSettingField::Priority:
            stored.priority = source.priority;
            break;
        case TickSettingField::Interval:
            stored.intervalSeconds = source.intervalSeconds;
            break;
        }

        value.HoldEditEffect(EditEffect::Ticks);
        auto assigned = value.AssignTickSettings(stored);
        value.ReleaseEditEffect(EditEffect::Ticks);
        return assigned;
    };
    if (FindActorRecord(object) != nullptr) {
        return With<Actor>(object, write);
    }

    return With<Component>(object, write);
}

// --- 선언 그래프 ---

void World::PruneTickDeclarations(TickDeclarations& node) noexcept {
    for (usize index = node.prerequisites.Size(); index > 0; --index) {
        if (!IsTickPointAlive(node.prerequisites[index - 1].point)) {
            auto removed = node.prerequisites.TryRemoveAt(index - 1);
            (void)removed;
        }
    }

    for (usize index = node.dependents.Size(); index > 0; --index) {
        if (!IsTickPointAlive(node.dependents[index - 1])) {
            auto removed = node.dependents.TryRemoveAt(index - 1);
            (void)removed;
        }
    }
}

Result<bool> World::TickDeclarationReaches(const TickPoint& from, const TickPoint& to) noexcept {
    // 방문 번호가 한 바퀴 돌면 모든 표시를 지운다.
    if (++tickDeclarationMark_ == 0) {
        tickDeclarations_.ForEach(
            [](const uint64&, TickDeclarations& node) noexcept { node.mark = 0; });

        tickDeclarationMark_ = 1;
    }

    const uint32 mark = tickDeclarationMark_;
    tickDeclarationStack_.Clear();
    auto pushed = tickDeclarationStack_.TryPushBack(from);
    if (!pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    // 선행 간선을 따라간다. 각 선언을 한 번만 펼친다(선형 시간).
    while (!tickDeclarationStack_.IsEmpty()) {
        const TickPoint current = tickDeclarationStack_.TryPopBack().Value();
        if (current == to) {
            return Result<bool>::Success(true);
        }

        TickDeclarations* node = tickDeclarations_.Find(TickPointKey(current));
        if (node == nullptr || !(node->self == current) || node->mark == mark) {
            continue;
        }

        node->mark = mark;
        for (const TickDependency& dependency : node->prerequisites) {
            if (!IsTickPointAlive(dependency.point)) {
                continue;
            }

            auto next = tickDeclarationStack_.TryPushBack(dependency.point);
            if (!next) {
                return Result<bool>::Failure(next.Error());
            }
        }
    }

    return Result<bool>::Success(false);
}

void World::WarnTickCycle(const TickPoint& before, const TickPoint& after,
                          bool automatic) noexcept {
    // 이름이 있는 곳이 이 경계다. Actor·Component에는 이름이 없어 "타입#slot"으로 알린다.
    auto describe = [this](ObjectHandle object, FixedStringBuilder& out) noexcept {
        auto named = With<Object>(object, [&](Object& value) noexcept {
            const TypeLease type = value.GetType();
            (void)out.TryAppendFormat("{}#{}", type.Name(), object.slot);
        });
        if (!named) {
            (void)out.TryAppendFormat("Object#{}", object.slot);
        }
    };

    char beforeStorage[MaxTickLabelBytes];
    char afterStorage[MaxTickLabelBytes];
    FixedStringBuilder beforeLabel{Span<char>(beforeStorage)};
    FixedStringBuilder afterLabel{Span<char>(afterStorage)};
    describe(before.object, beforeLabel);
    describe(after.object, afterLabel);
    LogContextScope scope("World", Name());
    if (automatic) {
        Log::Warning(
            LogWorldTick,
            "Skipped automatic tick prerequisite {Before} -> {After}: would create a cycle "
            "({Code})",
            beforeLabel.View(), afterLabel.View(), DiagAutoTickPrerequisiteCycleSkipped);
    } else {
        Log::Warning(LogWorldTick,
                     "Rejected tick prerequisite {Before} -> {After}: would create a cycle",
                     beforeLabel.View(), afterLabel.View());
    }
}

Result<void> World::AddTickPrerequisite(TickPoint dependent, TickPoint prerequisite,
                                        TickEdgeSource source) noexcept {
    if (!IsValidTickEdgeSource(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsTickPointAlive(dependent) || !IsTickPointAlive(prerequisite)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (IsTickTargetDestroying(dependent.object) || IsTickTargetDestroying(prerequisite.object)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    // 같은 hook 자신, 고정 스텝 hook과 가변 hook 사이(실행 횟수가 다르다)는 뜻이 없다.
    if (dependent == prerequisite ||
        (dependent.hook == TickHook::Fixed) != (prerequisite.hook == TickHook::Fixed)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 판정은 선언 시점의 설정·선언 비트다(15.3절 — 받지 않는 hook은 InvalidArgument).
    auto afterDeclared = IsTickPointDeclared(dependent);
    auto beforeDeclared = IsTickPointDeclared(prerequisite);
    if (!afterDeclared || !beforeDeclared) {
        return Result<void>::Failure(!afterDeclared ? afterDeclared.Error()
                                                    : beforeDeclared.Error());
    }

    if (!afterDeclared.Value() || !beforeDeclared.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 사용자 간선은 이제 걸 수 있는 자동 간선보다 앞서지 않는다. 떼기만 한 뒤에 거꾸로 걸면
    // 순환으로 거부해야 한다.
    if (source == TickEdgeSource::User) {
        RetrySkippedTickEdges();
    }

    // 두 선언을 만든다(재배치될 수 있으므로 포인터는 둘 다 만든 뒤 다시 찾는다).
    for (const TickPoint& point : {dependent, prerequisite}) {
        auto added = tickDeclarations_.FindOrAddWith(TickPointKey(point), [this]() noexcept {
            return Result<TickDeclarations>::Success(TickDeclarations(allocator_));
        });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        TickDeclarations& node = *added.Value().value;
        if (!(node.self == point)) {
            // 같은 slot을 다시 쓴 객체다(옛 선언은 파괴 정리가 지웠어야 하지만 남았으면 버린다).
            node.self = point;
            node.prerequisites.Clear();
            node.dependents.Clear();
        }
    }

    TickDeclarations* after = tickDeclarations_.Find(TickPointKey(dependent));
    TickDeclarations* before = tickDeclarations_.Find(TickPointKey(prerequisite));
    PruneTickDeclarations(*after);
    PruneTickDeclarations(*before);
    const uint8 bit = static_cast<uint8>(source);
    const TickHandle afterTick = RegisteredTick(dependent);
    const TickHandle beforeTick = RegisteredTick(prerequisite);
    const bool registered = ticks_.IsRegistered(afterTick) && ticks_.IsRegistered(beforeTick);
    for (TickDependency& existing : after->prerequisites) {
        if (existing.point == prerequisite) {
            existing.sources = static_cast<uint8>(existing.sources | bit);
            // 앞서 스케줄러 적용이 할당 실패로 빠졌을 수 있다. 중복 추가는 성공이므로 다시 맞춘다.
            return registered ? ticks_.AddPrerequisite(afterTick, beforeTick)
                              : Result<void>::Success();
        }
    }

    // prerequisite가 이미 (간접적으로) dependent 뒤에 있으면 새 간선은 순환이다. 등록 여부와 무관한
    // 선언 전체에서 본다(시작 전 선언끼리의 순환도 이 호출에서 거부한다 — ERD2·ERD5).
    auto cycle = TickDeclarationReaches(prerequisite, dependent);
    if (!cycle) {
        return Result<void>::Failure(cycle.Error());
    }

    if (cycle.Value()) {
        if (source != TickEdgeSource::User) {
            return SkipTickPrerequisite(dependent, prerequisite, source);
        }

        WarnTickCycle(prerequisite, dependent, false);
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    after = tickDeclarations_.Find(TickPointKey(dependent));
    before = tickDeclarations_.Find(TickPointKey(prerequisite));
    auto linked = after->prerequisites.TryPushBack(TickDependency{prerequisite, bit});
    if (!linked) {
        return linked;
    }

    auto back = before->dependents.TryPushBack(dependent);
    if (!back) {
        auto undone = after->prerequisites.TryPopBack();
        (void)undone;
        return back;
    }

    // 둘 다 이미 등록했으면 지금 스케줄러에 건다(아니면 늦게 등록하는 쪽이 건다).
    if (registered) {
        auto applied = ticks_.AddPrerequisite(afterTick, beforeTick);
        if (!applied) {
            // 선언 그래프가 스케줄러 그래프를 포함하므로 순환은 날 수 없다. 할당 실패면 되돌린다.
            after = tickDeclarations_.Find(TickPointKey(dependent));
            before = tickDeclarations_.Find(TickPointKey(prerequisite));
            auto undoneLink = after->prerequisites.TryPopBack();
            auto undoneBack = before->dependents.TryPopBack();
            (void)undoneLink;
            (void)undoneBack;
            return applied;
        }
    }

    return Result<void>::Success();
}

Result<void> World::SkipTickPrerequisite(const TickPoint& dependent, const TickPoint& prerequisite,
                                         TickEdgeSource source) noexcept {
    const uint8 bit = static_cast<uint8>(source);
    for (SkippedTickEdge& known : skippedTickEdges_) {
        if (known.dependent == dependent && known.prerequisite == prerequisite) {
            known.sources = static_cast<uint8>(known.sources | bit);
            return Result<void>::Success();
        }
    }

    auto kept = skippedTickEdges_.TryPushBack(SkippedTickEdge{dependent, prerequisite, bit});
    if (kept) {
        WarnTickCycle(prerequisite, dependent, true);
    }

    return kept;
}

bool World::ForgetSkippedTickEdge(const TickPoint& dependent, const TickPoint& prerequisite,
                                  TickEdgeSource source) noexcept {
    for (usize index = 0; index < skippedTickEdges_.Size(); ++index) {
        SkippedTickEdge& known = skippedTickEdges_[index];
        if (!(known.dependent == dependent) || !(known.prerequisite == prerequisite) ||
            !HasSource(known.sources, source)) {
            continue;
        }

        known.sources = static_cast<uint8>(known.sources & ~static_cast<uint8>(source));
        if (known.sources == 0) {
            (void)skippedTickEdges_.TryRemoveAt(index);
        }

        return true;
    }

    return false;
}

void World::RetrySkippedTickEdges() noexcept {
    if (!retriesSkippedTickEdges_) {
        return;
    }

    retriesSkippedTickEdges_ = false;
    // 하나만 걸 수 있으면 앞의 출처가 이긴다.
    for (const TickEdgeSource source : {TickEdgeSource::Attachment, TickEdgeSource::Framework,
                                        TickEdgeSource::Timing, TickEdgeSource::Target}) {
        for (usize index = 0; index < skippedTickEdges_.Size();) {
            const SkippedTickEdge edge = skippedTickEdges_[index];
            const auto cycle = HasSource(edge.sources, source)
                                   ? TickDeclarationReaches(edge.prerequisite, edge.dependent)
                                   : Result<bool>::Success(true);
            if (cycle && cycle.Value()) {
                ++index;
                continue;
            }

            // 순환이 아니므로 이 호출은 skippedTickEdges_를 바꾸지 않는다.
            const auto added = cycle
                                   ? AddTickPrerequisite(edge.dependent, edge.prerequisite, source)
                                   : Result<void>::Failure(cycle.Error());
            if (!added && added.Error() == ErrorCode::OutOfMemory) {
                // 다음 단계에서 다시 본다.
                retriesSkippedTickEdges_ = true;
                ++index;
                continue;
            }

            if (!added && added.Error() == ErrorCode::InvalidArgument) {
                // 지금은 그 hook을 받지 않는다. 다시 받을 수 있으므로 남긴다.
                ++index;
                continue;
            }

            // 걸렸거나, 대상이 없어졌다.
            const usize count = skippedTickEdges_.Size();
            (void)ForgetSkippedTickEdge(edge.dependent, edge.prerequisite, source);
            index += skippedTickEdges_.Size() == count ? 1 : 0;
        }
    }
}

Result<void> World::RemoveTickPrerequisite(TickPoint dependent, TickPoint prerequisite,
                                           TickEdgeSource source) noexcept {
    if (!IsValidTickEdgeSource(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TickDeclarations* after = tickDeclarations_.Find(TickPointKey(dependent));
    if (after == nullptr || !(after->self == dependent)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const uint8 bit = static_cast<uint8>(source);
    const bool wasSkipped = ForgetSkippedTickEdge(dependent, prerequisite, source);
    for (usize index = 0; index < after->prerequisites.Size(); ++index) {
        TickDependency& existing = after->prerequisites[index];
        if (!(existing.point == prerequisite) || !HasSource(existing.sources, source)) {
            continue;
        }

        existing.sources = static_cast<uint8>(existing.sources & ~bit);
        if (existing.sources != 0) {
            return Result<void>::Success();
        }

        auto removed = after->prerequisites.TryRemoveAt(index);
        (void)removed;
        retriesSkippedTickEdges_ = true;
        if (TickDeclarations* before = tickDeclarations_.Find(TickPointKey(prerequisite));
            before != nullptr && before->self == prerequisite) {
            for (usize at = 0; at < before->dependents.Size(); ++at) {
                if (before->dependents[at] == dependent) {
                    auto unlinked = before->dependents.TryRemoveAt(at);
                    (void)unlinked;
                    break;
                }
            }
        }

        const TickHandle afterTick = RegisteredTick(dependent);
        const TickHandle beforeTick = RegisteredTick(prerequisite);
        if (ticks_.IsRegistered(afterTick)) {
            // 선행이 이미 해제됐으면 스케줄러가 그 간선을 스스로 지운다(NotFound·StaleHandle 무시).
            auto detached = ticks_.RemovePrerequisite(afterTick, beforeTick);
            (void)detached;
        }

        return Result<void>::Success();
    }

    return wasSkipped ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

void World::ApplyTickDeclarations(const TickPoint& self, TickHandle handle,
                                  const TickHandle* primary) noexcept {
    // 받지 않던 hook을 다시 받는 것일 수 있다.
    for (const SkippedTickEdge& edge : skippedTickEdges_) {
        retriesSkippedTickEdges_ =
            retriesSkippedTickEdges_ || edge.dependent == self || edge.prerequisite == self;
    }

    TickDeclarations* node = tickDeclarations_.Find(TickPointKey(self));
    if (node == nullptr || !(node->self == self)) {
        return;
    }

    // 같은 객체의 다른 주 hook은 아직 레코드 사본에 기록되지 않았을 수 있다(Component는 모든 hook을
    // 등록한 뒤 사본을 맞춘다). 등록 중인 배열에서 찾는다. 보조 항목은 늘 레코드에 있다.
    auto lookup = [&](const TickPoint& point) noexcept {
        if (primary != nullptr && point.object == self.object &&
            HookIndex(point.hook) < detail::TickHookCount) {
            return primary[HookIndex(point.hook)];
        }

        return RegisteredTick(point);
    };

    PruneTickDeclarations(*node);
    // 실패(할당)는 순서 보장만 잃는다. 같은 의존을 다시 선언하면 다시 건다(AddTickPrerequisite).
    for (const TickDependency& dependency : node->prerequisites) {
        const TickHandle before = lookup(dependency.point);
        if (ticks_.IsRegistered(before)) {
            auto applied = ticks_.AddPrerequisite(handle, before);
            (void)applied;
        }
    }

    for (const TickPoint& dependent : node->dependents) {
        const TickHandle after = lookup(dependent);
        if (ticks_.IsRegistered(after)) {
            auto applied = ticks_.AddPrerequisite(after, handle);
            (void)applied;
        }
    }
}

void World::ForgetTickDeclarations(ObjectHandle object) noexcept {
    for (TickHook hook : EveryTickHook) {
        const TickPoint point{object, hook};
        TickDeclarations* node = tickDeclarations_.Find(TickPointKey(point));
        if (node == nullptr || !(node->self == point)) {
            continue;
        }

        // 상대 선언에 남은 이 객체의 참조를 지금 지운다(다시 건드리지 않는 선언에 죽은 참조가
        // 쌓이지 않게). 상대를 찾는 동안 이 선언은 재배치되지 않는다(Find만 한다).
        for (const TickDependency& dependency : node->prerequisites) {
            TickDeclarations* before = tickDeclarations_.Find(TickPointKey(dependency.point));
            if (before == nullptr || !(before->self == dependency.point)) {
                continue;
            }

            for (usize at = before->dependents.Size(); at > 0; --at) {
                if (before->dependents[at - 1] == point) {
                    auto removed = before->dependents.TryRemoveAt(at - 1);
                    (void)removed;
                }
            }
        }

        for (const TickPoint& dependent : node->dependents) {
            TickDeclarations* after = tickDeclarations_.Find(TickPointKey(dependent));
            if (after == nullptr || !(after->self == dependent)) {
                continue;
            }

            for (usize at = after->prerequisites.Size(); at > 0; --at) {
                if (after->prerequisites[at - 1].point == point) {
                    auto removed = after->prerequisites.TryRemoveAt(at - 1);
                    (void)removed;
                }
            }
        }

        retriesSkippedTickEdges_ = retriesSkippedTickEdges_ || !node->prerequisites.IsEmpty() ||
                                   !node->dependents.IsEmpty();
        tickDeclarations_.Erase(TickPointKey(point));
    }

    for (usize index = skippedTickEdges_.Size(); index > 0; --index) {
        const SkippedTickEdge& edge = skippedTickEdges_[index - 1];
        if (edge.dependent.object == object || edge.prerequisite.object == object) {
            (void)skippedTickEdges_.TryRemoveAt(index - 1);
        }
    }
}

void World::UpdateAttachmentTicks(ObjectHandle child, ObjectHandle oldParent,
                                  ObjectHandle newParent) noexcept {
    for (TickHook hook : AllTickHooks) {
        if (!oldParent.IsNull()) {
            auto detached = RemoveTickPrerequisite({child, hook}, {oldParent, hook},
                                                   TickEdgeSource::Attachment);
            (void)detached;
        }

        // 어느 한쪽이 그 hook을 받지 않으면 InvalidArgument이며 간선이 없다(UE: 둘 다 tick 가능할
        // 때만).
        if (!newParent.IsNull()) {
            auto attached =
                AddTickPrerequisite({child, hook}, {newParent, hook}, TickEdgeSource::Attachment);
            (void)attached;
        }
    }
}

// --- 실행 중 설정 변경 ---

Result<void> World::SetTickPhase(ObjectHandle object, TickPhase phase) noexcept {
    auto settings = ReadTickSettings(object);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    if (IsTickTargetDestroying(object)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    TickSettings changed = settings.Value();
    changed.phase = phase;
    if (!changed.tick || !IsValidTickSettings(changed)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TickHandle handle = RegisteredTick({object, TickHook::Update});
    if (ticks_.IsRegistered(handle)) {
        auto applied = ticks_.SetPhase(handle, phase);
        if (!applied) {
            return applied;
        }
    }

    return WriteTickSetting(object, TickSettingField::Phase, changed);
}

Result<void> World::SetTickPriority(ObjectHandle object, int32 priority) noexcept {
    auto settings = ReadTickSettings(object);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    if (IsTickTargetDestroying(object)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    TickSettings changed = settings.Value();
    changed.priority = priority;
    for (TickHook hook : AllTickHooks) {
        const TickHandle handle = RegisteredTick({object, hook});
        if (ticks_.IsRegistered(handle)) {
            auto applied = ticks_.SetPriority(handle, priority);
            (void)applied;
        }
    }

    return WriteTickSetting(object, TickSettingField::Priority, changed);
}

Result<void> World::SetTickInterval(ObjectHandle object, double intervalSeconds) noexcept {
    if (!math::IsFinite(intervalSeconds) || intervalSeconds < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto settings = ReadTickSettings(object);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    if (IsTickTargetDestroying(object)) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    TickSettings changed = settings.Value();
    changed.intervalSeconds = intervalSeconds;
    for (TickHook hook : AllTickHooks) {
        const TickHandle handle = RegisteredTick({object, hook});
        if (ticks_.IsRegistered(handle)) {
            auto applied = ticks_.SetInterval(handle, intervalSeconds);
            (void)applied;
        }
    }

    return WriteTickSetting(object, TickSettingField::Interval, changed);
}

Result<TickPhase> World::GetTickEffectivePhase(TickPoint point) const noexcept {
    const TickHandle handle = RegisteredTick(point);
    if (!ticks_.IsRegistered(handle)) {
        return Result<TickPhase>::Failure(ErrorCode::NotFound);
    }

    return ticks_.EffectivePhase(handle);
}

// --- 엔진 단계 자리 ---

Result<void> World::SetEngineStage(EngineStage stage, EngineStageFunction function,
                                   void* user) noexcept {
    const uint32 index = static_cast<uint32>(stage);
    if (index >= EngineStageCount || function == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (engineStages_[index].function != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    engineStages_[index] = {function, user};
    engineStageNanoseconds_[index] = 0;
    return Result<void>::Success();
}

void World::ClearEngineStage(EngineStage stage) noexcept {
    const uint32 index = static_cast<uint32>(stage);
    if (index < EngineStageCount) {
        engineStages_[index] = {};
        engineStageNanoseconds_[index] = 0;
    }
}

void World::RunTickableSubsystems(const TickPhaseFrame& frame) noexcept {
    for (WorldSubsystem* subsystem : tickables_) {
        TickSubsystem(*subsystem, frame);
    }
}

void World::RunEditorTickableSubsystems() noexcept {
    TickPhaseFrame frame;
    frame.deltaSeconds = lastStep_.deltaSeconds;
    frame.unscaledDeltaSeconds = lastStep_.unscaledDeltaSeconds;
    frame.frameIndex = lastStep_.frameIndex;
    frame.paused = IsFramePaused();
    HookScope hooks(*this);
    for (WorldSubsystem* subsystem : tickables_) {
        if (subsystem->TickInEditor()) {
            TickSubsystem(*subsystem, frame);
        }
    }
}

bool World::SubsystemsWantEditorFrame() const noexcept {
    const bool paused = IsFramePaused();
    for (const WorldSubsystem* subsystem : tickables_) {
        // 돌지 않을 것의 요청을 세면 편집기가 쉬지 못한다.
        if (subsystem->TickInEditor() && (!paused || subsystem->TickWhenPaused()) &&
            subsystem->WantsEditorFrame()) {
            return true;
        }
    }

    return false;
}

void World::TickSubsystem(WorldSubsystem& subsystem, const TickPhaseFrame& frame) noexcept {
    // pause 중에는 TickWhenPaused인 것만 unscaled delta로(TickScheduler pause 정책과 같다).
    if (frame.paused && !subsystem.TickWhenPaused()) {
        return;
    }

    TickContext context;
    context.phase = TickPhase::LateUpdate;
    context.unscaledDeltaSeconds = frame.unscaledDeltaSeconds;
    context.frameIndex = frame.frameIndex;
    context.paused = frame.paused;
    context.deltaSeconds = frame.paused ? frame.unscaledDeltaSeconds : frame.deltaSeconds;
    subsystem.OnTick(*this, context);
}

void World::RunFrameBeginSubsystems(const TickPhaseFrame& frame) noexcept {
    TickContext context;
    context.phase = TickPhase::PrePhysics;
    context.deltaSeconds = frame.deltaSeconds;
    context.unscaledDeltaSeconds = frame.unscaledDeltaSeconds;
    context.frameIndex = frame.frameIndex;
    context.paused = frame.paused;
    HookScope hooks(*this);
    for (usize index = 0; index < subsystems_.Count(); ++index) {
        subsystems_.At(index)->OnFrameBegin(*this, context);
    }
}

void World::RunPhaseSubsystems(TickPhase phase, const TickPhaseFrame& frame, bool begin) noexcept {
    TickContext context;
    context.phase = phase;
    context.deltaSeconds = frame.deltaSeconds;
    context.unscaledDeltaSeconds = frame.unscaledDeltaSeconds;
    context.frameIndex = frame.frameIndex;
    context.paused = frame.paused;
    ChangeWindow window(*this);
    HookScope hooks(*this);
    for (usize index = 0; index < subsystems_.Count(); ++index) {
        if (begin) {
            subsystems_.At(index)->OnPhaseBegin(*this, context);
        } else {
            subsystems_.At(index)->OnPhaseEnd(*this, context);
        }
    }
}

void World::RunFrameEndSubsystems(const TickPhaseFrame& frame) noexcept {
    TickContext context;
    context.phase = TickPhase::PreRender;
    context.deltaSeconds = frame.deltaSeconds;
    context.unscaledDeltaSeconds = frame.unscaledDeltaSeconds;
    context.frameIndex = frame.frameIndex;
    context.paused = frame.paused;
    HookScope hooks(*this);
    for (usize index = 0; index < subsystems_.Count(); ++index) {
        subsystems_.At(index)->OnFrameEnd(*this, context);
    }
}

Result<void> World::RunEngineStage(EngineStage stage, TickPhase phase,
                                   const TickPhaseFrame& frame) noexcept {
    const EngineStageSlot slot = engineStages_[static_cast<uint32>(stage)];
    if (slot.function == nullptr) {
        return Result<void>::Success();
    }

    // 엔진 단계 콜백 하나가 스크립트 단계다(7.4절 ERD104 — 끝에 지연 변경을 적용한다).
    ChangeWindow window(*this);
    TickContext context;
    context.phase = phase;
    context.deltaSeconds = frame.deltaSeconds;
    context.unscaledDeltaSeconds = frame.unscaledDeltaSeconds;
    context.frameIndex = frame.frameIndex;
    context.paused = frame.paused;
    // 고정 스텝마다의 자리는 그 스텝 번호를 받는다(사용자 Fixed hook과 같다 — 15.4절).
    if (stage == EngineStage::PhysicsSimulate || stage == EngineStage::ScriptFixedResume ||
        stage == EngineStage::NetStepBegin || stage == EngineStage::NetStepEnd ||
        stage == EngineStage::StepSimulate) {
        context.fixedStepIndex = frame.fixedStepIndex;
        context.fixedStepCount = frame.fixedStepCount;
    }

    const uint64 started = platform::MonotonicNanoseconds();
    auto ran = slot.function(*this, context, slot.user);
    // 프레임 안 모든 실행의 합이다(PhysicsSimulate는 스텝마다 돈다 — 프레임 시작에 0으로 둔다).
    engineStageNanoseconds_[static_cast<uint32>(stage)] +=
        platform::MonotonicNanoseconds() - started;
    if (!ran) {
        ++engineStageFailures_;
    }

    return ran;
}

namespace {

const char* TickHookName(uint8 hook) noexcept {
    switch (static_cast<TickHook>(hook)) {
    case TickHook::Update:
        return "OnTick";
    case TickHook::Fixed:
        return "OnFixedTick";
    case TickHook::Late:
        return "OnLateTick";
    case TickHook::Function0:
        return "OnTickFunction0";
    case TickHook::Function1:
        return "OnTickFunction1";
    case TickHook::Function2:
        return "OnTickFunction2";
    case TickHook::Function3:
        return "OnTickFunction3";
    }

    return "?";
}

// 엔진 단계 자리가 그 Tick 단계의 시작(Tick 항목 전)인지다(15.4절). 아니면 끝(Tick 항목 뒤)이다.
bool StageRunsAtStart(EngineStage stage) noexcept {
    return stage == EngineStage::Timers || stage == EngineStage::TickableSubsystems ||
           stage == EngineStage::CameraUpdate || stage == EngineStage::ScriptInput ||
           stage == EngineStage::ScriptFixedResume || stage == EngineStage::ScriptResume ||
           stage == EngineStage::CrowdUpdate || stage == EngineStage::NetReceive ||
           stage == EngineStage::NetStepBegin || stage == EngineStage::NetStarted ||
           stage == EngineStage::ScriptStarted || stage == EngineStage::NetReconcile ||
           stage == EngineStage::NetInterpolate || stage == EngineStage::StepSimulate;
}

// 덤프에 쓰는 자리 설명이다(15.4절).
const char* StagePlace(EngineStage stage, bool atStart) noexcept {
    switch (stage) {
    case EngineStage::ScriptInput:
        return "before starts";
    case EngineStage::CrowdUpdate:
        return "after starts";
    case EngineStage::NetStarted:
    case EngineStage::ScriptStarted:
        return "right after starts";
    case EngineStage::ScriptFixedResume:
        return "before each fixed step";
    case EngineStage::PhysicsSimulate:
        return "after each fixed step";
    case EngineStage::ScriptFrameEnd:
        return "after destroy cleanup";
    case EngineStage::LevelStreaming:
        return "after script frame end";
    case EngineStage::NetReceive:
        return "before script input";
    case EngineStage::NetSend:
        return "after level streaming";
    case EngineStage::NetStepBegin:
        return "first in each fixed step";
    case EngineStage::NetReconcile:
        return "after network receive";
    case EngineStage::NetInterpolate:
        return "after network reconcile";
    case EngineStage::NetStepEnd:
        return "last in each fixed step";
    case EngineStage::StepSimulate:
        return "before the fixed hooks of each step";
    case EngineStage::StepView:
        return "after physics results";
    default:
        return atStart ? "at start" : "at end";
    }
}

// 그 단계 끝·시작의 엔진 단계 자리다(15.4절).
bool StageBelongsTo(EngineStage stage, TickPhase phase) noexcept {
    switch (stage) {
    case EngineStage::PhysicsSimulate:
    case EngineStage::PhysicsResults:
    case EngineStage::SkeletalPhysicsFinalize:
    case EngineStage::StepView:
        return phase == TickPhase::Physics;
    case EngineStage::Timers:
    case EngineStage::TickableSubsystems:
    case EngineStage::CameraUpdate:
        return phase == TickPhase::LateUpdate;
    case EngineStage::NetReceive:
    case EngineStage::NetReconcile:
    case EngineStage::NetInterpolate:
    case EngineStage::ScriptInput:
    case EngineStage::NetStarted:
    case EngineStage::ScriptStarted:
    case EngineStage::CrowdUpdate:
        return phase == TickPhase::PrePhysics;
    case EngineStage::NetStepBegin:
    case EngineStage::NetStepEnd:
    case EngineStage::StepSimulate:
    case EngineStage::ScriptFixedResume:
        return phase == TickPhase::Physics;
    case EngineStage::ScriptResume:
        return phase == TickPhase::PostPhysics;
    case EngineStage::ScriptFrameEnd:
    case EngineStage::LevelStreaming:
    case EngineStage::NetSend:
        return phase == TickPhase::PreRender;
    case EngineStage::Count:
        break;
    }

    return false;
}

} // namespace

Result<void> World::DumpTickGraph(String& out) noexcept {
    // 대상 이름은 "타입#slot"이다(Actor·Component에는 이름이 없다 — WarnTickCycle과 같다).
    // Subsystem Tick 함수는 "Subsystem 이름"이다(16.8절 ERD195).
    auto label = [this](const TickTarget& target, FixedStringBuilder& text) noexcept {
        if (target.kind == detail::TickKindSubsystem) {
            (void)text.TryAppendFormat("Subsystem {}", subsystems_.NameAt(target.slot));
            return;
        }

        const ObjectHandle object = target.object;
        auto named = With<Object>(object, [&](Object& value) noexcept {
            const TypeLease type = value.GetType();
            (void)text.TryAppendFormat("{}#{}", type.Name(), object.slot);
        });
        if (!named) {
            (void)text.TryAppendFormat("Object#{}", object.slot);
        }
    };

    Result<void> written = AppendFormatted(
        out, "World {} tick graph{}\n", Name(),
        ticks_.ArePhaseChangesPending() ? " (phase changes pending until the next frame)" : "");
    // 그 단계의 엔진 단계 자리를 실행 위치(시작·끝)에 맞춰 쓴다.
    auto stages = [&](TickPhase phase, bool atStart) noexcept {
        for (uint32 stage = 0; written && stage < EngineStageCount; ++stage) {
            const auto kind = static_cast<EngineStage>(stage);
            if (StageBelongsTo(kind, phase) && StageRunsAtStart(kind) == atStart) {
                written = AppendFormatted(out, "    [engine stage {} {} {}]\n",
                                          EngineStageName(kind), StagePlace(kind, atStart),
                                          engineStages_[stage].function != nullptr ? "registered"
                                                                                   : "empty");
            }
        }
    };
    for (uint32 index = 0; written && index < TickPhaseCount; ++index) {
        const auto phase = static_cast<TickPhase>(index);
        written = AppendFormatted(out, "  {}{}:\n", TickPhaseName(phase),
                                  ticks_.IsOrderStale(phase) ? " (order rebuilt at next run)" : "");
        stages(phase, true);
        ticks_.ForEachInPhase(phase, [&](const TickEntryInfo& info) noexcept {
            if (!written) {
                return;
            }

            char storage[MaxTickLabelBytes];
            FixedStringBuilder name{Span<char>(storage)};
            label(info.target, name);
            written = AppendFormatted(out, "    {} {} priority={} interval={}{}{}{}", name.View(),
                                      TickHookName(info.target.hook), info.priority,
                                      info.intervalSeconds, info.enabled ? "" : " disabled",
                                      info.tickWhenPaused ? " whenPaused" : "",
                                      info.pending ? " pending" : "");
            if (written && info.requested != info.effective) {
                written = AppendFormatted(out, " demotedFrom={}", TickPhaseName(info.requested));
            }

            if (written) {
                written = out.TryAppend("\n");
            }

            for (TickHandle prerequisite : info.prerequisites) {
                auto target = ticks_.TargetOf(prerequisite);
                if (!written || !target) {
                    continue;
                }

                char before[MaxTickLabelBytes];
                FixedStringBuilder beforeName{Span<char>(before)};
                label(target.Value(), beforeName);
                written = AppendFormatted(out, "      after {} {}\n", beforeName.View(),
                                          TickHookName(target.Value().hook));
            }
        });
        stages(phase, false);
    }

    return written;
}

Result<void> World::DumpSubsystems(String& out) const noexcept {
    char storage[MaxTickLabelBytes];
    FixedStringBuilder layer{Span<char>(storage)};
    (void)layer.TryAppendFormat("World {}", Name());
    return subsystems_.Describe(out, layer.View());
}

Result<void> AppendSubsystemLayer(String& out, StringView layer,
                                  Span<const char* const> initialized,
                                  Span<const SkippedSubsystem> skipped) noexcept {
    Result<void> written = AppendFormatted(out, "{} subsystems ({} initialized, {} skipped)\n",
                                           layer, static_cast<uint32>(initialized.Size()),
                                           static_cast<uint32>(skipped.Size()));
    for (usize index = 0; written && index < initialized.Size(); ++index) {
        written = AppendFormatted(out, "  {}. {}\n", static_cast<uint32>(index + 1),
                                  StringView(initialized[index]));
    }

    for (const SkippedSubsystem& item : skipped) {
        if (!written) {
            break;
        }

        written = item.reason == SubsystemSkipReason::MissingDependency
                      ? AppendFormatted(out, "  skipped {}: dependency {} was not created\n",
                                        StringView(item.name), StringView(item.missing))
                      : AppendFormatted(out, "  skipped {}: not wanted\n", StringView(item.name));
    }

    return written;
}

} // namespace rocks
