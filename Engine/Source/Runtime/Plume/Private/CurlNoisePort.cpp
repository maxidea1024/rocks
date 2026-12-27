#include "PlumeAllocator.h"
#include "PlumeCurlNoisePortRuntime.h"

#include <Core/Move.h>
#include <Plume/CurlNoisePort.h>

// curl noise 포트다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.2절).
namespace rocks {

CurlNoisePort::CurlNoisePort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
}

bool CurlNoisePort::Equals(const PlumeDataPort& other) const noexcept {
    return static_cast<const CurlNoisePort&>(other).seed == seed;
}

Result<void> CurlNoisePort::CopyToInternal(const PlumePortCopyTarget& target,
                                           PlumeDataPort& destination) const noexcept {
    (void)target;
    static_cast<CurlNoisePort&>(destination).seed = seed;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
CurlNoisePort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    auto made = UniquePtr<PlumeCurlNoisePortRuntime>::TryMake(detail::PlumeAllocator(), seed);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
