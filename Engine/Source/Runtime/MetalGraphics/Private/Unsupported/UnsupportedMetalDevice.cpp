#include <MetalGraphics/MetalDevice.h>

namespace rocks::graphics {

// Metal이 없는 플랫폼이다. 동작하는 척하지 않고 Unsupported를 반환한다.
Result<UniquePtr<Device>> CreateMetalDevice(Allocator&, const DeviceDesc&,
                                            DeviceCreateReport* report) noexcept {
    if (report != nullptr) {
        *report = DeviceCreateReport{};
        report->code = ErrorCode::Unsupported;
    }

    return Result<UniquePtr<Device>>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::graphics
