#include <HlodBuildInterface/HlodSourceTable.h>

#include <Object/TypeRegistry.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::HlodSourceTable)

namespace rocks {

HlodSourceTable::HlodSourceTable(Allocator& allocator) noexcept : converters_(allocator) {
}

HlodSourceConverter* HlodSourceTable::FindExact(TypeId type) const noexcept {
    for (HlodSourceConverter* converter : converters_) {
        if (converter->ComponentType() == type) {
            return converter;
        }
    }

    return nullptr;
}

Result<void> HlodSourceTable::Add(HlodSourceConverter& converter) noexcept {
    const TypeId type = converter.ComponentType();
    if (type == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindExact(type) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return converters_.TryPushBack(&converter);
}

bool HlodSourceTable::Remove(const HlodSourceConverter& converter) noexcept {
    for (usize index = 0; index < converters_.Size(); ++index) {
        if (converters_[index] == &converter) {
            // 클래스마다 하나뿐이라 차례에는 뜻이 없다.
            converters_[index] = converters_[converters_.Size() - 1];
            (void)converters_.TryPopBack();
            return true;
        }
    }

    return false;
}

Result<HlodSourceConverter*> HlodSourceTable::Find(TypeRegistry& types,
                                                   TypeId type) const noexcept {
    using Found = Result<HlodSourceConverter*>;
    // 기반 클래스는 파생 클래스보다 먼저 등록되므로 사슬은 끝이 있다.
    for (TypeId current = type; !(current == TypeId{});) {
        if (HlodSourceConverter* converter = FindExact(current); converter != nullptr) {
            return Found::Success(converter);
        }

        auto lease = types.Acquire(current);
        if (!lease) {
            return Found::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return Found::Success(nullptr);
}

} // namespace rocks
