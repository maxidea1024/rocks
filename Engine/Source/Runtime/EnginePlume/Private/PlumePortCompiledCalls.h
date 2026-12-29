#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>

namespace rocks {

// 컴파일 결과의 모든 스크립트에서 포트 근원 source로 부르는 함수 가운데 matches(이름)가 참인 것이
// 있는가다(UE FunctionNeedsCpuAccess·UvMappingUsage의 "이 DI를 부르는 함수" 훑기 — Docs/Design/
// Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절). compiled가 null이면 거짓이다.
template <class Matches>
bool PlumePortCallsAny(const PlumeCompiledSystemData* compiled, uint32 source,
                       const Matches& matches) noexcept {
    if (compiled == nullptr) {
        return false;
    }

    for (int32 index = 0;; ++index) {
        const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(*compiled, index);
        if (script == nullptr) {
            return false;
        }

        for (const PlumeCompiledExternalData& external : script->externals) {
            if (external.port >= script->ports.Size() ||
                script->ports[external.port].source != source) {
                continue;
            }

            if (matches(external.function.View())) {
                return true;
            }
        }
    }
}

} // namespace rocks
