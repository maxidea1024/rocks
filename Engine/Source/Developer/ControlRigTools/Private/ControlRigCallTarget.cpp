#include "ControlRigCallTarget.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

Result<ControlRigCallTarget> ControlRigCallTarget::Read(Span<const uint8> properties,
                                                        Allocator& allocator) noexcept {
    using Read = Result<ControlRigCallTarget>;
    auto reader = OpenRigNodeProperties(GeneratedType<ControlRigCallFunctionProperties>::Schema(),
                                        properties, allocator);
    auto rig =
        reader ? reader.Value().ReadGuid("rig", Guid{}) : Result<Guid>::Failure(reader.Error());
    auto function =
        rig ? reader.Value().ReadGuid("function", Guid{}) : Result<Guid>::Failure(rig.Error());
    if (!function) {
        return function.Error() == ErrorCode::OutOfMemory ? Read::Failure(function.Error())
                                                          : Read::Success(ControlRigCallTarget());
    }

    return Read::Success(ControlRigCallTarget{rig.Value(), function.Value()});
}

} // namespace rocks
