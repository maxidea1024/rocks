#include "StaticMeshPortCpuAccess.h"

#include "StaticMeshPortNames.h"

#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>

namespace rocks {

namespace {

namespace names = static_mesh_port;

// UE FunctionNeedsCpuAccess의 안전 목록이다(2506–2540).
constexpr StringView NoCpuAccessFunctions[] = {
    names::IsValid,
    names::GetPreSkinnedLocalBounds,
    names::GetMeshBounds,
    names::GetMeshBoundsWS,
    names::GetLocalToWorld,
    names::GetLocalToWorldInverseTransposed,
    names::GetWorldVelocity,
    names::SetInstanceIndex,
    names::GetSocketCount,
    names::GetFilteredSocketCount,
    names::GetUnfilteredSocketCount,
    names::RandomSocket,
    names::RandomFilteredSocket,
    names::RandomUnfilteredSocket,
    names::GetSocketTransform,
    names::GetSocketTransformWS,
    names::GetSocketTransformWSInterpolated,
    names::GetFilteredSocketTransform,
    names::GetFilteredSocketTransformWS,
    names::GetFilteredSocketTransformWSInterpolated,
    names::GetUnfilteredSocketTransform,
    names::GetUnfilteredSocketTransformWS,
    names::GetUnfilteredSocketTransformWSInterpolated,
    names::GetFilteredSocket,
    names::GetUnfilteredSocket,
};

// 컴파일 결과의 모든 스크립트에서 포트 근원 source로 부르는 함수 가운데 matches(이름)가 참인 것이
// 있는가다.
template <class Matches>
bool PortCallsAny(const PlumeCompiledSystemData* compiled, uint32 source,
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

} // namespace

bool StaticMeshFunctionNeedsCpuAccess(StringView function) noexcept {
    for (const StringView safe : NoCpuAccessFunctions) {
        if (safe == function) {
            return false;
        }
    }

    return true;
}

bool StaticMeshPortCallsNeedCpuAccess(const PlumeCompiledSystemData* compiled,
                                      uint32 source) noexcept {
    return PortCallsAny(compiled, source, [](StringView function) noexcept {
        return StaticMeshFunctionNeedsCpuAccess(function);
    });
}

bool StaticMeshPortCallsUvLookup(const PlumeCompiledSystemData* compiled, uint32 source) noexcept {
    return PortCallsAny(compiled, source, [](StringView function) noexcept {
        return function == names::GetTriangleCoordAtUV || function == names::GetTriangleCoordInAabb;
    });
}

} // namespace rocks
