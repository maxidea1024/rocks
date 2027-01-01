#include <Plume/PlumeCompiledSystemData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledSystemData::PlumeCompiledSystemData() noexcept
    : emitters(detail::PlumeAllocator()), userNames(detail::PlumeAllocator()),
      liveConstants(detail::PlumeAllocator()), emitterOrder(detail::PlumeAllocator()),
      staticVariables(detail::PlumeAllocator()), portSources(detail::PlumeAllocator()),
      collections(detail::PlumeAllocator()), collectionParameters(detail::PlumeAllocator()) {
}

const PlumeCompiledStaticVariable*
PlumeFindCompiledStaticVariable(const PlumeCompiledSystemData& data, StringView name) noexcept {
    usize low = 0;
    usize high = data.staticVariables.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order = CompareIgnoringAsciiCase(data.staticVariables[middle].name.View(), name);
        if (order == 0) {
            return &data.staticVariables[middle];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

const PlumeCompiledScriptData* PlumeCompiledScriptAt(const PlumeCompiledSystemData& data,
                                                     int32 script) noexcept {
    // 시스템 스크립트 둘(생성·갱신) 뒤 이미터 slot마다 입자 생성·갱신(활성만)·처리기·단계
    // 차례다(읽기의 CompiledReadScriptOrder와 같다).
    constexpr int32 SystemScriptCount = 2;
    constexpr int32 ParticleScriptCount = 2;
    if (script < 0) {
        return nullptr;
    }

    if (script < SystemScriptCount) {
        return script == 0 ? &data.systemSpawn : &data.systemUpdate;
    }

    int32 remaining = script - SystemScriptCount;
    for (const PlumeCompiledEmitterData& emitter : data.emitters) {
        if (emitter.enabled) {
            if (remaining < ParticleScriptCount) {
                return remaining == 0 ? &emitter.particleSpawn : &emitter.particleUpdate;
            }

            remaining -= ParticleScriptCount;
        }

        const int32 handlers = static_cast<int32>(emitter.eventHandlerScripts.Size());
        if (remaining < handlers) {
            return &emitter.eventHandlerScripts[static_cast<usize>(remaining)];
        }

        remaining -= handlers;
        const int32 stages = static_cast<int32>(emitter.simStageScripts.Size());
        if (remaining < stages) {
            return &emitter.simStageScripts[static_cast<usize>(remaining)];
        }

        remaining -= stages;
    }

    return nullptr;
}

} // namespace rocks
