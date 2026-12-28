#include <EnginePlume/CameraPort.h>

#include "EnginePlumeAllocator.h"

#include <Core/Move.h>
#include <EnginePlume/CameraPortRuntime.h>

// CameraPort다(Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.1절 — UE
// UNiagaraDataInterfaceCamera Equals·CopyToInternal).
namespace rocks {

CameraPort::CameraPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
}

bool CameraPort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& camera = static_cast<const CameraPort&>(other);
    return camera.playerControllerIndex == playerControllerIndex &&
           camera.requireCurrentFrameData == requireCurrentFrameData;
}

Result<void> CameraPort::CopyToInternal(const PlumePortCopyTarget& target,
                                        PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& camera = static_cast<CameraPort&>(destination);
    camera.playerControllerIndex = playerControllerIndex;
    camera.requireCurrentFrameData = requireCurrentFrameData;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
CameraPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    Allocator& allocator = detail::EnginePlumeAllocator();
    auto made = UniquePtr<CameraPortRuntime>::TryMake(allocator, allocator, playerControllerIndex,
                                                      requireCurrentFrameData);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
