#include <ControlRig/RigPinCountProperties.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

Result<uint32> ReadRigPinCount(nodegraph::NodePropertyReader& properties) noexcept {
    auto count = properties.ReadInteger("count", RigPinCountProperties::DefaultCount);
    if (!count) {
        return Result<uint32>::Failure(count.Error());
    }

    return count.Value() >= 1 && count.Value() <= RigPinCountProperties::MaxCount
               ? Result<uint32>::Success(static_cast<uint32>(count.Value()))
               : Result<uint32>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
