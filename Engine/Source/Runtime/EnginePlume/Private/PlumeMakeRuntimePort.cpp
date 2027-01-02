#include "PlumeMakeRuntimePort.h"

#include "EnginePlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumePortRuntimeSource.h>

namespace rocks {

Result<UniquePtr<PlumePortRuntime>> PlumeMakeRuntimePort(const PlumeRuntimePortInput& input,
                                                         PlumeTypeId type, StringView name,
                                                         usize index,
                                                         ObjectHandle object) noexcept {
    using PortResult = Result<UniquePtr<PlumePortRuntime>>;
    ErrorCode error = ErrorCode::CorruptData;
    if (!object.IsNull() && input.warnedMeshes != nullptr) {
        StringBuilder<> label(input.warnedMeshes->GetAllocator());
        if (!label.TryAppendFormat("{} port {}", input.owner, index)) {
            return PortResult::Failure(ErrorCode::OutOfMemory);
        }

        PlumePortRuntimeSource portSource;
        portSource.registry = input.registry;
        portSource.access = input.access;
        portSource.meshBounds = input.meshBounds;
        portSource.warnedMeshes = input.warnedMeshes;
        portSource.label = label.View();
        auto made = PlumeMakePortRuntime(portSource, object, type);
        if (made) {
            return made;
        }

        error = made.Error() == ErrorCode::TypeMismatch ? ErrorCode::CorruptData : made.Error();
    }

    Log::Error(LogEnginePlume,
               "Plume {Kind} {Owner} port {Index} ({Name}) has no usable runtime "
               "object ({Error})",
               input.kind, input.owner, index, name, ErrorCodeName(error));
    return PortResult::Failure(error);
}

} // namespace rocks
