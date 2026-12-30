#include <ControlRig/ControlRigValue.h>
#include <ControlRig/RigValueTraits.h>
#include <Core/Assert.h>
#include <Core/Containers/Span.h>

namespace rocks {

Result<void> ReadControlRigValue(const ControlRigValue& value, RigValueType type, bool isArray,
                                 RigArray& out) noexcept {
    if (static_cast<uint32>(type) >= RigValueTypeCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (value.numbers.IsEmpty() && value.names.IsEmpty()) {
        return out.Reset(type, isArray ? 0 : 1);
    }

    // 이름은 원소마다 하나씩 따로 적는다. 나머지 수의 개수는 타입이 정한다.
    const bool hasName = type == RigValueType::Name || type == RigValueType::Element;
    const uint32 width = RigValueLayoutOf(type).numberCount;
    if (width == 0) {
        // 수로 적을 수 없는 타입이다.
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 written = hasName ? width - 1 : width;
    const usize count = hasName ? value.names.Size() : value.numbers.Size() / width;
    if (value.numbers.Size() != count * written || value.names.Size() != (hasName ? count : 0) ||
        count > RigArray::MaxCount || (!isArray && count != 1)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reset = out.Reset(type, static_cast<uint32>(count)); !reset) {
        return reset;
    }

    for (uint32 index = 0; index < count; ++index) {
        const usize first = static_cast<usize>(index) * written;
        bool isRead = false;
        if (hasName) {
            // 이름의 번호가 마지막 수다.
            double numbers[2] = {};
            ROCKS_ASSERT(width <= 2);
            if (written != 0) {
                numbers[0] = value.numbers[first];
            }

            numbers[width - 1] = static_cast<double>(index);
            isRead = ReadRigValue(type, Span<const double>(numbers, width), value.names.View(),
                                  out.At(index));
        } else {
            isRead = ReadRigValue(type, Span<const double>(value.numbers.Data() + first, width),
                                  Span<const Name>(), out.At(index));
        }

        if (!isRead) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
