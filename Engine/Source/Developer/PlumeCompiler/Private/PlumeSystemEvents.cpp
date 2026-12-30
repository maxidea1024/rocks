#include "PlumeSystemEvents.h"
#include "PlumeCompilerAllocator.h"
#include "PlumeSystemEventChecks.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Plume/PlumeScriptRole.h>

namespace rocks::detail {

namespace {

// 실행 순서 DFS의 이미터 상태다.
constexpr uint8 OrderUnvisited = 0;
constexpr uint8 OrderOnPath = 1;
constexpr uint8 OrderDone = 2;

// 이벤트 합치기 메시지다(자리 node·role, emitter는 그 이미터 — 06.12.11 PU4e5).
Result<void> EventAddMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                             PlumeScriptRole role, Guid emitter, Guid node,
                             StringView subject) noexcept {
    PlumeCompileMessage message(PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = role;
    message.emitter = emitter;
    message.node = node;
    if (!message.subject.TryAppend(subject) || !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// subject가 이름 글인 메시지다.
Result<void> EventAddNameMessage(NamePool& names, PlumeCompiledSystem& result,
                                 PlumeCompileMessageCode code, PlumeScriptRole role, Guid emitter,
                                 Guid node, Name subject) noexcept {
    auto lease = names.Acquire(subject);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return EventAddMessage(result, code, role, emitter, node, lease.Value().View());
}

// payload 목록으로 만든 생성기 layout이다(이름·타입은 번역이 확인했다).
Result<void> EventLayout(NamePool& names, Span<const PlumeScriptAttribute> variables,
                         PlumeDataSetLayout& layout) noexcept {
    for (const PlumeScriptAttribute& variable : variables) {
        auto lease = names.Acquire(variable.name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto added = layout.AddVariable(lease.Value().View(), variable.type);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

// 생성기 layout과 payload 목록(이름·타입 차례)이 같은가.
Result<bool> EventSameLayout(NamePool& names, const PlumeDataSetLayout& layout,
                             Span<const PlumeScriptAttribute> variables) noexcept {
    if (static_cast<usize>(layout.VariableCount()) != variables.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < variables.Size(); ++index) {
        auto lease = names.Acquire(variables[index].name);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        const PlumeDataSetVariable variable = layout.Variable(static_cast<int32>(index));
        if (variable.name != lease.Value().View() || variable.type != variables[index].type) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// 생성기 중 이름 글이 name인 것의 번호다(없으면 -1).
Result<int32> EventFindGenerator(NamePool& names,
                                 Span<const PlumeCompiledEventGenerator> generators,
                                 Name name) noexcept {
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<int32>::Failure(lease.Error());
    }

    for (usize index = 0; index < generators.Size(); ++index) {
        if (generators[index].name.View() == lease.Value().View()) {
            return Result<int32>::Success(static_cast<int32>(index));
        }
    }

    return Result<int32>::Success(-1);
}

// 생성기 차례를 이름 바이트 차례로 정렬한다(삽입 정렬 — 생성기는 많아야 7개씩 두 스크립트다).
void EventSortGenerators(Array<PlumeCompiledEventGenerator>& generators) noexcept {
    for (usize index = 1; index < generators.Size(); ++index) {
        usize slot = index;
        while (slot > 0 && StringView::CompareBytes(generators[slot - 1].name.View(),
                                                    generators[slot].name.View()) > 0) {
            PlumeCompiledEventGenerator moved = Move(generators[slot]);
            generators[slot] = Move(generators[slot - 1]);
            generators[slot - 1] = Move(moved);
            --slot;
        }
    }
}

// slot의 id 이미터 번호다(없으면 -1).
int32 EventFindEmitter(const PlumeSystemCompileRequest& request, Guid id) noexcept {
    for (usize slot = 0; slot < request.emitters.Size(); ++slot) {
        if (request.emitters[slot].id == id) {
            return static_cast<int32>(slot);
        }
    }

    return -1;
}

// 이미터 slot의 실행 순서 의존(활성 이미터만, 자기 뺌 — 요청 차례 다음 처리기 차례)이다. 없는
// id는 요청 검사가 EmitterNotFound로 막았다(합성은 유효한 요청만 온다).
Result<void> EventDependencies(const PlumeSystemCompileRequest& request, usize slot,
                               Array<int32>& out) noexcept {
    const PlumeSystemCompileEmitter& emitter = request.emitters[slot];
    const auto add = [&](int32 dependency) noexcept {
        if (dependency < 0 || dependency == static_cast<int32>(slot) ||
            !request.emitters[static_cast<usize>(dependency)].enabled) {
            return true;
        }

        return out.TryPushBack(dependency).IsOk();
    };
    for (const Guid id : emitter.emitterDependencies) {
        if (!(id == Guid()) && !add(EventFindEmitter(request, id))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const PlumeSystemCompileEventHandler& handler : emitter.eventHandlers) {
        if (!add(PlumeEventSourceSlot(request, slot, handler))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlumeCheckLinkEventWrites(NamePool& names, const PlumeCompiledScript& spawn,
                                       const PlumeCompiledScript& update, Guid emitter,
                                       PlumeCompiledSystem& result) noexcept {
    for (const PlumeCompiledScriptEvent& written : update.eventsWritten) {
        for (const PlumeCompiledScriptEvent& earlier : spawn.eventsWritten) {
            if (earlier.name != written.name) {
                continue;
            }

            auto added = EventAddNameMessage(
                names, result, PlumeCompileMessageCode::DuplicateEventWrite,
                PlumeScriptRole::ParticleUpdate, emitter, written.node, written.name);
            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeComposeEventGenerators(NamePool& names, usize emitterIndex,
                                         PlumeCompiledSystem& result) noexcept {
    Array<PlumeCompiledEventGenerator> generators(PlumeCompilerAllocator());
    const Guid emitter = result.emitters[emitterIndex].id;
    for (const bool spawn : {true, false}) {
        const PlumeCompiledEmitter& slot = result.emitters[emitterIndex];
        const PlumeCompiledScript& script = spawn ? slot.particleSpawn : slot.particleUpdate;
        for (const PlumeCompiledScriptEvent& event : script.eventsWritten) {
            auto found = EventFindGenerator(names, generators.View(), event.name);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            if (found.Value() >= 0) {
                // 생성이 먼저라 이 쪽은 갱신이다(생성 한 스크립트 안 겹침은 번역이 막았다).
                PlumeCompiledEventGenerator& shared = generators[static_cast<usize>(found.Value())];
                auto same = EventSameLayout(names, shared.layout, event.variables.View());
                if (!same) {
                    return Result<void>::Failure(same.Error());
                }

                if (!same.Value()) {
                    auto added = EventAddNameMessage(
                        names, result, PlumeCompileMessageCode::EventLayoutMismatch,
                        PlumeScriptRole::ParticleUpdate, emitter, event.node, event.name);
                    if (!added) {
                        return added;
                    }

                    continue;
                }

                shared.updateDataSet = event.dataSet;
                continue;
            }

            PlumeCompiledEventGenerator generator(PlumeCompilerAllocator());
            (spawn ? generator.spawnDataSet : generator.updateDataSet) = event.dataSet;
            auto lease = names.Acquire(event.name);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (!generator.name.TryAppend(lease.Value().View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto built = EventLayout(names, event.variables.View(), generator.layout); !built) {
                return built;
            }

            if (!generators.TryPushBack(Move(generator))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    EventSortGenerators(generators);

    result.emitters[emitterIndex].eventGenerators = Move(generators);
    return Result<void>::Success();
}

Result<void> PlumeComposeEventHandlers(const PlumeSystemCompileRequest& request,
                                       Span<const uint8> composed,
                                       PlumeCompiledSystem& result) noexcept {
    NamePool& names = request.registry.Names();
    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        if (!emitter.enabled) {
            continue;
        }

        for (usize handlerIndex = 0; handlerIndex < emitter.eventHandlers.Size(); ++handlerIndex) {
            const PlumeSystemCompileEventHandler& handler = emitter.eventHandlers[handlerIndex];
            PlumeCompiledEventHandler compiled;
            compiled.id = handler.id;
            compiled.mode = handler.mode;
            compiled.spawnNumber = handler.spawnNumber;
            compiled.maxEventsPerFrame = handler.maxEventsPerFrame;
            compiled.minSpawnNumber = handler.minSpawnNumber;
            compiled.randomSpawnNumber = handler.randomSpawnNumber;
            compiled.updateInitialValues = handler.updateInitialValues;
            const int32 source = PlumeEventSourceSlot(request, index, handler);
            // 없는 원천은 요청 검사가 막았다(EmitterNotFound) — 비활성과 같이 이벤트 없음이다.
            compiled.sourceEmitter = source >= 0 ? source : PlumeEventSourceDisabled;
            const PlumeCompiledEmitter* sourceSlot =
                source >= 0 ? &result.emitters[static_cast<usize>(source)] : nullptr;
            const bool sourceComposed =
                sourceSlot != nullptr && composed[static_cast<usize>(source)] != 0;
            if (sourceComposed) {
                auto found = EventFindGenerator(names, sourceSlot->eventGenerators.View(),
                                                handler.sourceEventName);
                if (!found) {
                    return Result<void>::Failure(found.Error());
                }

                compiled.sourceGenerator = found.Value();
                if (compiled.sourceGenerator < 0) {
                    auto added =
                        EventAddNameMessage(names, result, PlumeCompileMessageCode::EventNotFound,
                                            PlumeScriptRole::ParticleEvent, emitter.id,
                                            handler.output, handler.sourceEventName);
                    if (!added) {
                        return added;
                    }
                }
            }

            // 처리기 ReadEvent는 원천 생성기 layout을 열 번호로 읽는다(차례까지 같아야 한다).
            const PlumeCompiledEmitter& slot = result.emitters[index];
            if (compiled.sourceGenerator >= 0 && handlerIndex < slot.eventHandlerScripts.Size()) {
                const PlumeCompiledEventGenerator& generator =
                    sourceSlot->eventGenerators[static_cast<usize>(compiled.sourceGenerator)];
                for (const PlumeCompiledScriptEvent& read :
                     slot.eventHandlerScripts[handlerIndex].eventsRead) {
                    auto same = EventSameLayout(names, generator.layout, read.variables.View());
                    if (!same) {
                        return Result<void>::Failure(same.Error());
                    }

                    if (same.Value()) {
                        continue;
                    }

                    auto added = EventAddNameMessage(
                        names, result, PlumeCompileMessageCode::EventLayoutMismatch,
                        PlumeScriptRole::ParticleEvent, emitter.id, read.node, read.name);
                    if (!added) {
                        return added;
                    }
                }
            }

            if (!result.emitters[index].eventHandlers.TryPushBack(compiled)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeComputeEmitterOrder(const PlumeSystemCompileRequest& request,
                                      PlumeCompiledSystem& result) noexcept {
    Allocator& allocator = PlumeCompilerAllocator();
    const usize count = request.emitters.Size();
    // 이미터마다 의존 목록(dependencies의 [first, first + size) 구간)이다.
    Array<int32> dependencies(allocator);
    Array<usize> first(allocator);
    Array<usize> size(allocator);
    Array<uint8> state(allocator);
    Array<int32> priority(allocator);
    if (!first.TryResize(count) || !size.TryResize(count) || !state.TryResize(count) ||
        !priority.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize slot = 0; slot < count; ++slot) {
        first[slot] = dependencies.Size();
        state[slot] = OrderUnvisited;
        priority[slot] = 0;
        if (request.emitters[slot].enabled) {
            if (auto added = EventDependencies(request, slot, dependencies); !added) {
                return added;
            }
        }

        size[slot] = dependencies.Size() - first[slot];
    }

    // DFS(slot 차례로 시작, 의존은 목록 차례 — 경로는 명시 stack, 다음 의존 번호를 함께 둔다).
    Array<usize> path(allocator);
    Array<usize> next(allocator);
    bool warned = false;
    for (usize start = 0; start < count; ++start) {
        if (!request.emitters[start].enabled || state[start] != OrderUnvisited) {
            continue;
        }

        state[start] = OrderOnPath;
        if (!path.TryPushBack(start) || !next.TryPushBack(0)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        while (!path.IsEmpty()) {
            const usize current = path.Last();
            if (next.Last() < size[current]) {
                const usize dependency =
                    static_cast<usize>(dependencies[first[current] + next.Last()]);
                ++next.Last();
                if (state[dependency] == OrderOnPath) {
                    // 뒤 간선(순환) — 이 의존 하나만 무시한다(PUD156).
                    if (!warned) {
                        warned = true;
                        const PlumeSystemCompileEmitter& emitter = request.emitters[current];
                        auto added = EventAddMessage(
                            result, PlumeCompileMessageCode::EmitterOrderCycle,
                            PlumeScriptRole::SystemSpawn, emitter.id, Guid(), emitter.name);
                        if (!added) {
                            return added;
                        }
                    }

                    continue;
                }

                if (state[dependency] == OrderUnvisited) {
                    state[dependency] = OrderOnPath;
                    if (!path.TryPushBack(dependency) || !next.TryPushBack(0)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }

                continue;
            }

            // 끝난 의존만 센다(경로 위 의존은 무시한 뒤 간선이다).
            int32 highest = -1;
            for (usize index = 0; index < size[current]; ++index) {
                const usize dependency = static_cast<usize>(dependencies[first[current] + index]);
                if (state[dependency] == OrderDone && priority[dependency] > highest) {
                    highest = priority[dependency];
                }
            }

            priority[current] = highest + 1;
            state[current] = OrderDone;
            static_cast<void>(path.TryPopBack());
            static_cast<void>(next.TryPopBack());
        }
    }

    // 우선순위 오름차순, 같으면 slot 차례(삽입 정렬 — 안정).
    result.emitterOrder.Clear();
    for (usize slot = 0; slot < count; ++slot) {
        if (!request.emitters[slot].enabled) {
            continue;
        }

        if (!result.emitterOrder.TryPushBack(static_cast<int32>(slot))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        usize at = result.emitterOrder.Size() - 1;
        while (at > 0 &&
               priority[static_cast<usize>(result.emitterOrder[at - 1])] > priority[slot]) {
            result.emitterOrder[at] = result.emitterOrder[at - 1];
            --at;
        }

        result.emitterOrder[at] = static_cast<int32>(slot);
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
