#include "PlumeCookPortChecks.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCookCall.h>
#include <Plume/PlumePortRegistry.h>

// 포트 쿠킹 검사 부르기다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.9절 — PUD600).
namespace rocks {

namespace {

// script의 외부 함수 선언 가운데 근원 source를 부르는 것을 calls 뒤에 더한다.
Result<void> AppendSourceCalls(const PlumeCompiledScriptData& script, uint32 source, int32 emitter,
                               bool localSpace, Array<PlumePortCookCall>& calls) noexcept {
    for (const PlumeCompiledExternalData& external : script.externals) {
        if (external.port >= script.ports.Size() || script.ports[external.port].source != source) {
            continue;
        }

        PlumePortCookCall call;
        call.function = external.function.View();
        call.variadicInputs = external.variadicInputs.View();
        call.variadicOutputs = external.variadicOutputs.View();
        call.emitter = emitter;
        call.localSpace = localSpace;
        if (auto pushed = calls.TryPushBack(call); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 시스템·이미터의 모든 스크립트에서 근원 source의 호출을 모은다(스크립트 차례).
Result<void> CollectSourceCalls(const PlumeCookPortCheckInput& input, uint32 source,
                                Array<PlumePortCookCall>& calls) noexcept {
    const PlumeCompiledSystemData& compiled = input.compiled;
    for (const PlumeCompiledScriptData* script : {&compiled.systemSpawn, &compiled.systemUpdate}) {
        if (auto appended = AppendSourceCalls(*script, source, -1, false, calls); !appended) {
            return appended;
        }
    }

    for (usize slot = 0; slot < compiled.emitters.Size(); ++slot) {
        const PlumeCompiledEmitterData& emitter = compiled.emitters[slot];
        const int32 index = static_cast<int32>(slot);
        const bool local = slot < input.localSpace.Size() && input.localSpace[slot];
        for (const PlumeCompiledScriptData* script :
             {&emitter.particleSpawn, &emitter.particleUpdate}) {
            if (auto appended = AppendSourceCalls(*script, source, index, local, calls);
                !appended) {
                return appended;
            }
        }

        for (const PlumeCompiledScriptData& script : emitter.eventHandlerScripts) {
            if (auto appended = AppendSourceCalls(script, source, index, local, calls); !appended) {
                return appended;
            }
        }

        for (const PlumeCompiledScriptData& script : emitter.simStageScripts) {
            if (auto appended = AppendSourceCalls(script, source, index, local, calls); !appended) {
                return appended;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlumeCookRunPortChecks(const PlumeCookPortCheckInput& input,
                                    Array<PlumePortCookWarning>& out) noexcept {
    const PlumeCompiledSystemData& compiled = input.compiled;
    Array<PlumePortCookCall> calls(out.GetAllocator());
    for (usize index = 0; index < compiled.portSources.Size(); ++index) {
        if (index >= input.sources.Size() || input.sources[index].IsNull()) {
            continue;
        }

        const PlumeCompiledPortSourceData& source = compiled.portSources[index];
        const PlumePortClassDesc* desc = PlumePortRegistry::Find(source.type);
        if (desc == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (desc->cookCheck == nullptr) {
            continue;
        }

        calls.Clear();
        if (auto collected = CollectSourceCalls(input, static_cast<uint32>(index), calls);
            !collected) {
            return collected;
        }

        const PlumePortCookCheckContext context{.registry = input.registry,
                                                .access = input.access,
                                                .port = input.sources[index],
                                                .portName = source.name.View(),
                                                .calls = calls.View(),
                                                .sources = input.sources,
                                                .find = input.find,
                                                .findUser = input.findUser};
        if (auto checked = desc->cookCheck(context, out); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
