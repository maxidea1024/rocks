#include "PlumeAllocator.h"
#include "PlumeArrayPortElement.h"
#include "PlumeArrayPortNames.h"
#include "PlumeArrayPortRuntime.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Plume/ArrayPortBase.h>
#include <Plume/PlumeArrayPortTraits.h>
#include <Plume/BoolArrayPort.h>
#include <Plume/ColorArrayPort.h>
#include <Plume/FloatArrayPort.h>
#include <Plume/IdArrayPort.h>
#include <Plume/Int32ArrayPort.h>
#include <Plume/MatrixArrayPort.h>
#include <Plume/PositionArrayPort.h>
#include <Plume/QuatArrayPort.h>
#include <Plume/UInt8ArrayPort.h>
#include <Plume/Vector2ArrayPort.h>
#include <Plume/Vector4ArrayPort.h>
#include <Plume/VectorArrayPort.h>

// 배열 포트 열둘의 같음·복사·실행 객체다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.1·9.13.3절).
namespace rocks {

namespace {

template <class Port>
bool SameArrayPort(const Port& left, const Port& right) noexcept {
    if (left.maxElements != right.maxElements || left.gpuSyncMode != right.gpuSyncMode ||
        left.values.Size() != right.values.Size()) {
        return false;
    }

    for (usize index = 0; index < left.values.Size(); ++index) {
        if (!detail::PlumeSameArrayElementBits(left.values[index], right.values[index])) {
            return false;
        }
    }

    return true;
}

template <class Port>
Result<void> CopyArrayPort(const Port& source, Port& destination) noexcept {
    destination.values.Clear();
    if (auto appended = destination.values.TryAppend(source.values.View()); !appended) {
        return appended;
    }

    destination.maxElements = source.maxElements;
    destination.gpuSyncMode = source.gpuSyncMode;
    return Result<void>::Success();
}

template <class Port>
Result<UniquePtr<PlumePortRuntime>> MakeArrayPortRuntime(const Port& port, StringView typeName,
                                                         bool atomics) noexcept {
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    using Element = typename PlumeArrayPortTraits<Port>::Element;
    if (port.maxElements < 0) {
        return RuntimeResult::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = detail::PlumeAllocator();
    Array<Element> values(allocator);
    if (auto appended = values.TryAppend(port.values.View()); !appended) {
        return RuntimeResult::Failure(appended.Error());
    }

    // UE FNiagaraUtilities::ShouldSyncCpuToGpu: SyncCpuToGpu·SyncBoth면 CPU 쪽 변경을 GPU에 보낸다
    // (08.30.2절).
    const bool syncCpuToGpu = port.gpuSyncMode == PlumeGpuSyncMode::SyncCpuToGpu ||
                              port.gpuSyncMode == PlumeGpuSyncMode::SyncBoth;
    auto made = UniquePtr<detail::PlumeArrayPortRuntime<Element>>::TryMake(
        allocator, allocator, Move(values), port.maxElements, typeName, atomics, syncCpuToGpu);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace

ArrayPortBase::ArrayPortBase(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
}

bool FloatArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const FloatArrayPort&>(other));
}

Result<void> FloatArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                            PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<FloatArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
FloatArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::FloatType, false);
}

bool Vector2ArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const Vector2ArrayPort&>(other));
}

Result<void> Vector2ArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                              PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<Vector2ArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
Vector2ArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::Vector2Type, false);
}

bool VectorArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const VectorArrayPort&>(other));
}

Result<void> VectorArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                             PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<VectorArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
VectorArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::VectorType, false);
}

bool PositionArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const PositionArrayPort&>(other));
}

Result<void> PositionArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                               PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<PositionArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
PositionArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::PositionType, false);
}

bool Vector4ArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const Vector4ArrayPort&>(other));
}

Result<void> Vector4ArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                              PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<Vector4ArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
Vector4ArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::Vector4Type, false);
}

bool ColorArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const ColorArrayPort&>(other));
}

Result<void> ColorArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                            PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<ColorArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
ColorArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::ColorType, false);
}

bool QuatArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const QuatArrayPort&>(other));
}

Result<void> QuatArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                           PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<QuatArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
QuatArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::QuatType, false);
}

bool MatrixArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const MatrixArrayPort&>(other));
}

Result<void> MatrixArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                             PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<MatrixArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
MatrixArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::MatrixType, false);
}

bool Int32ArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const Int32ArrayPort&>(other));
}

Result<void> Int32ArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                            PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<Int32ArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
Int32ArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::Int32Type, true);
}

bool UInt8ArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const UInt8ArrayPort&>(other));
}

Result<void> UInt8ArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                            PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<UInt8ArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
UInt8ArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::UInt8Type, false);
}

bool BoolArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const BoolArrayPort&>(other));
}

Result<void> BoolArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                           PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<BoolArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
BoolArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::BoolType, false);
}

bool IdArrayPort::Equals(const PlumeDataPort& other) const noexcept {
    return SameArrayPort(*this, static_cast<const IdArrayPort&>(other));
}

Result<void> IdArrayPort::CopyToInternal(const PlumePortCopyTarget& target,
                                         PlumeDataPort& destination) const noexcept {
    (void)target;
    return CopyArrayPort(*this, static_cast<IdArrayPort&>(destination));
}

Result<UniquePtr<PlumePortRuntime>>
IdArrayPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return MakeArrayPortRuntime(*this, plume_array_port::IdType, false);
}

} // namespace rocks
