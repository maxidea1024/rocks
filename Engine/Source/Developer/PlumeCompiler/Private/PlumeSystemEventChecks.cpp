#include "PlumeSystemEventChecks.h"
#include "PlumeCompilerAllocator.h"

#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>

namespace rocks::detail {

namespace {

// SingleParticle 처리기 메시지의 subject다(UnsupportedFeature "{Name} isn't supported here yet").
constexpr StringView EventCheckSingleParticleSubject = "SingleParticle";

// 처리기 검사 메시지다(role SystemSpawn, emitter는 처리기를 가진 이미터 — 06.12.11 PU4e5).
Result<void> EventCheckAddMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                                  StringView subject, Guid emitter) noexcept {
    PlumeCompileMessage message(PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = PlumeScriptRole::SystemSpawn;
    message.emitter = emitter;
    if (!message.subject.TryAppend(subject) || !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// subject가 id 글자(RFC 9562 꼴)인 메시지다.
Result<void> EventCheckAddIdMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                                    Guid subject, Guid emitter) noexcept {
    auto text = TryFormat(PlumeCompilerAllocator(), "{}", subject);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    return EventCheckAddMessage(result, code, text.Value().View(), emitter);
}

// output이 handler의 처리기 출력 노드인지 본다(꺼지지 않은 Plume.Output, 역할 ParticleEvent,
// stageId == handler — 꺼진 노드는 자산 요청처럼 없는 것으로 본다). 맞으면 빈 값, 아니면
// OutputNodeMissing, 노드 property를 읽지 못하면(손상) InvalidNodeProperties다(조용히
// OutputNodeMissing으로 바꾸지 않는다). 오류: OutOfMemory.
Result<Optional<PlumeCompileMessageCode>> EventCheckOutput(const PlumeSystemCompileRequest& request,
                                                           const nodegraph::GraphDocument& document,
                                                           Guid output, Guid handler) noexcept {
    using Out = Result<Optional<PlumeCompileMessageCode>>;
    auto outputType = request.registry.Names().TryFind(PlumeNodeTypeName(PlumeNodeKind::Output));
    const nodegraph::GraphReadView view(document, request.registry);
    const nodegraph::Graph* graph = view.FindGraph(document.mainGraph);
    const nodegraph::GraphNode* node = graph != nullptr ? view.FindNode(*graph, output) : nullptr;
    if (!outputType || node == nullptr || node->type != outputType.Value() ||
        node->enableState == nodegraph::NodeEnableState::Disabled) {
        return Out::Success(PlumeCompileMessageCode::OutputNodeMissing);
    }

    auto reader =
        nodegraph::NodePropertyReader::Open(PlumeCompilerAllocator(), node->properties.bytes.View(),
                                            GeneratedType<PlumeOutputNodeProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Out::Failure(reader.Error())
                   : Out::Success(PlumeCompileMessageCode::InvalidNodeProperties);
    }

    auto role = reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Module));
    auto stageId = reader.Value().ReadGuid("stageId", Guid{});
    if (!role || !stageId) {
        const bool outOfMemory = (!role && role.Error() == ErrorCode::OutOfMemory) ||
                                 (!stageId && stageId.Error() == ErrorCode::OutOfMemory);
        return outOfMemory ? Out::Failure(ErrorCode::OutOfMemory)
                           : Out::Success(PlumeCompileMessageCode::InvalidNodeProperties);
    }

    if (role.Value() != static_cast<int64>(PlumeScriptRole::ParticleEvent) ||
        !(stageId.Value() == handler)) {
        return Out::Success(PlumeCompileMessageCode::OutputNodeMissing);
    }

    return Out::Success(Optional<PlumeCompileMessageCode>());
}

// 처리기 수 필드에 음수가 있는가.
bool EventCheckHasNegativeCount(const PlumeSystemCompileEventHandler& handler) noexcept {
    return handler.spawnNumber < 0 || handler.maxEventsPerFrame < 0 || handler.minSpawnNumber < 0;
}

} // namespace

int32 PlumeEventSourceSlot(const PlumeSystemCompileRequest& request, usize emitterIndex,
                           const PlumeSystemCompileEventHandler& handler) noexcept {
    if (handler.sourceEmitterId == Guid()) {
        return static_cast<int32>(emitterIndex);
    }

    for (usize slot = 0; slot < request.emitters.Size(); ++slot) {
        if (request.emitters[slot].id == handler.sourceEmitterId) {
            return request.emitters[slot].enabled ? static_cast<int32>(slot)
                                                  : PlumeEventSourceDisabled;
        }
    }

    return PlumeEventSourceMissing;
}

Result<void> PlumeCheckEventHandlers(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                     PlumeCompiledSystem& result, bool& valid) noexcept {
    const PlumeSystemCompileEmitter& emitter = request.emitters[emitterIndex];
    const Span<const PlumeSystemCompileEventHandler> handlers = emitter.eventHandlers;
    for (usize index = 0; index < handlers.Size(); ++index) {
        const PlumeSystemCompileEventHandler& handler = handlers[index];
        bool duplicate = false;
        for (usize earlier = 0; earlier < index; ++earlier) {
            duplicate = duplicate || handlers[earlier].id == handler.id;
        }

        // id가 없거나 겹치면 출력 노드 짝을 가릴 수 없으므로 이 처리기의 나머지 검사를 건너뛴다.
        if (handler.id == Guid() || duplicate) {
            valid = false;
            auto added = EventCheckAddIdMessage(
                result, PlumeCompileMessageCode::InvalidNodeProperties, handler.id, emitter.id);
            if (!added) {
                return added;
            }

            continue;
        }

        // 문서가 없는 활성 이미터는 이미터 검사가 이미 OutputNodeMissing을 냈다.
        if (emitter.document != nullptr) {
            auto checked = EventCheckOutput(request, *emitter.document, handler.output, handler.id);
            if (!checked) {
                return Result<void>::Failure(checked.Error());
            }

            if (checked.Value().HasValue()) {
                valid = false;
                auto added =
                    EventCheckAddIdMessage(result, *checked.Value(), handler.id, emitter.id);
                if (!added) {
                    return added;
                }
            }
        }

        if (handler.mode > PlumeScriptExecutionMode::SingleParticle ||
            EventCheckHasNegativeCount(handler)) {
            valid = false;
            auto added = EventCheckAddIdMessage(
                result, PlumeCompileMessageCode::InvalidNodeProperties, handler.id, emitter.id);
            if (!added) {
                return added;
            }
        }

        if (handler.mode == PlumeScriptExecutionMode::SingleParticle) {
            valid = false;
            auto added = EventCheckAddMessage(result, PlumeCompileMessageCode::UnsupportedFeature,
                                              EventCheckSingleParticleSubject, emitter.id);
            if (!added) {
                return added;
            }
        }

        const int32 source = PlumeEventSourceSlot(request, emitterIndex, handler);
        if (source == PlumeEventSourceMissing) {
            valid = false;
            auto added = EventCheckAddIdMessage(result, PlumeCompileMessageCode::EmitterNotFound,
                                                handler.sourceEmitterId, emitter.id);
            if (!added) {
                return added;
            }
        } else if (source == PlumeEventSourceDisabled) {
            auto added = EventCheckAddIdMessage(
                result, PlumeCompileMessageCode::EventSourceDisabled, handler.id, emitter.id);
            if (!added) {
                return added;
            }
        }
    }

    // 순서 의존 id는 시스템의 이미터여야 한다(낡은 id를 조용히 버리지 않는다 — 8.21.3절).
    for (const Guid id : emitter.emitterDependencies) {
        bool found = id == Guid();
        for (usize slot = 0; !found && slot < request.emitters.Size(); ++slot) {
            found = request.emitters[slot].id == id;
        }

        if (!found) {
            valid = false;
            auto added = EventCheckAddIdMessage(result, PlumeCompileMessageCode::EmitterNotFound,
                                                id, emitter.id);
            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
