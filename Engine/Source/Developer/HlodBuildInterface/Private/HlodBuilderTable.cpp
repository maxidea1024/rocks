#include <HlodBuildInterface/HlodBuilderTable.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::HlodBuilderTable)

namespace rocks {

HlodBuilderTable::HlodBuilderTable(Allocator& allocator) noexcept : builders_(allocator) {
}

const HlodBuilder* HlodBuilderTable::Find(StringView name) const noexcept {
    for (const HlodBuilder* builder : builders_) {
        if (builder->Name() == name) {
            return builder;
        }
    }

    return nullptr;
}

Result<void> HlodBuilderTable::Add(const HlodBuilder& builder) noexcept {
    if (builder.Name().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(builder.Name()) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return builders_.TryPushBack(&builder);
}

bool HlodBuilderTable::Remove(const HlodBuilder& builder) noexcept {
    for (usize index = 0; index < builders_.Size(); ++index) {
        if (builders_[index] == &builder) {
            // 이름마다 하나뿐이라 차례에는 뜻이 없다.
            builders_[index] = builders_[builders_.Size() - 1];
            (void)builders_.TryPopBack();
            return true;
        }
    }

    return false;
}

} // namespace rocks
