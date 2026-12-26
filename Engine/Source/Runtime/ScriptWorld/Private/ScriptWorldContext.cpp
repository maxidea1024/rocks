#include <ScriptWorld/ScriptWorldContext.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>

namespace rocks {

WeakObjectRef<WorldService>
ScriptWorldContext::Service(ClassRef<WorldService> type) const noexcept {
    // serviceTypes는 subsystem이 services와 나란히 둔다(길이가 다르면 짧은 쪽까지만 본다).
    const usize count =
        services.Size() < serviceTypes.Size() ? services.Size() : serviceTypes.Size();
    for (usize index = 0; index < count; ++index) {
        if (serviceTypes[index] == type.Id()) {
            return WeakObjectRef<WorldService>(services[index]);
        }
    }

    return WeakObjectRef<WorldService>();
}

WeakObjectRef<ScriptWorldSystem>
ScriptWorldContext::System(ClassRef<ScriptWorldSystem> type) const noexcept {
    return host != nullptr ? WeakObjectRef<ScriptWorldSystem>(host->FindOrCreateSystem(type.Id()))
                           : WeakObjectRef<ScriptWorldSystem>();
}

} // namespace rocks
