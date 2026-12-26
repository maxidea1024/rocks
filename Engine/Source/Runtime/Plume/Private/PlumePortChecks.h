#pragma once

#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeVm/PlumeVmProgram.h>

namespace rocks::detail {

// 프로그램의 외부 함수 선언이 컴파일 결과 externals와 맞는가(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.5절 대조 — 9.8.8절 "수·portSlot·이름"). 수가 같고, 선언마다
// portSlot이 externals[i].port이고 이름이 externals[i].function이며, 그 원소가 ports 범위 안이고
// 원소 source가 portSources 범위 안이어야 한다. 묶음(시스템 스크립트)과 이미터 스크립트 읽기가
// 쓴다.
inline bool PlumeExternalsMatch(const PlumeVmProgram& program,
                                const PlumeCompiledScriptData& script,
                                const PlumeCompiledSystemData& data) noexcept {
    if (program.ExternalCount() != script.externals.Size()) {
        return false;
    }

    for (uint32 index = 0; index < program.ExternalCount(); ++index) {
        const PlumeVmExternalDecl decl = program.External(index);
        const PlumeCompiledExternalData& external = script.externals[index];
        if (decl.portSlot != external.port || external.port >= script.ports.Size() ||
            decl.name != external.function.View() ||
            script.ports[external.port].source >= data.portSources.Size()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::detail
