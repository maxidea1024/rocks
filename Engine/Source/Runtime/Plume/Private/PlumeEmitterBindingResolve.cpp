#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterBinding.h>
#include <Plume/PlumeEmitterBindingResolve.h>

// 이미터 결합 풀이다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.3절).
namespace rocks {

namespace {

int32 EmitterSlotByName(const PlumeCompiledSystemData& compiled, StringView name) noexcept {
    for (usize index = 0; index < compiled.emitters.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(compiled.emitters[index].name.View(), name)) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

} // namespace

int32 PlumeResolveEmitterBinding(PlumeEmitterBindingMode mode, StringView emitterName,
                                 const PlumeCompiledSystemData& compiled, uint32 source) noexcept {
    if (mode == PlumeEmitterBindingMode::Other) {
        return emitterName.IsEmpty() ? -1 : EmitterSlotByName(compiled, emitterName);
    }

    // Self: origin 원소의 sourceEmitter다(입자 스크립트 원소는 9.8.8절 검사상 늘 자기 이미터).
    const PlumeCompiledPortSourceData& entry = compiled.portSources[source];
    const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(compiled, entry.script);
    if (script == nullptr || entry.element < 0 ||
        static_cast<usize>(entry.element) >= script->ports.Size()) {
        return -1;
    }

    const PlumeCompiledPortData& element = script->ports[static_cast<usize>(entry.element)];
    return element.sourceEmitter.IsEmpty()
               ? -1
               : EmitterSlotByName(compiled, element.sourceEmitter.View());
}

bool PlumeSameEmitterBinding(const PlumeEmitterBinding& left,
                             const PlumeEmitterBinding& right) noexcept {
    return left.mode == right.mode &&
           EqualsIgnoringAsciiCase(left.emitterName.View(), right.emitterName.View());
}

} // namespace rocks
