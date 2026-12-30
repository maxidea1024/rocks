#include "BakeLevels.h"

#include <Core/Algorithms.h>
#include <World/World.h>

namespace rocks::bake_extract {

namespace BakeLevels_cpp {

namespace {

bool IsListed(Span<const ObjectHandle> levels, ObjectHandle level) noexcept {
    for (const ObjectHandle candidate : levels) {
        if (candidate == level) {
            return true;
        }
    }

    return false;
}

} // namespace

} // namespace BakeLevels_cpp

Result<void> CheckBuildLevels(World& world, Span<const ObjectHandle> buildLevels) noexcept {
    for (const ObjectHandle level : buildLevels) {
        // 영구 Level은 패키지가 없어 결과를 둘 곳이 없다.
        if (!world.HasLevel(level) || level == world.PersistentLevel()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 인스턴스의 결과는 주 Level 자료에 있어 따로 구울 수 없다.
        auto instance = world.GetLevelInstanceGuid(level);
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        if (!(instance.Value() == Guid{})) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> ListBakeLevels(World& world, Span<const ObjectHandle> buildLevels,
                            Array<BakeLevel>& out) noexcept {
    using namespace BakeLevels_cpp;
    out.Clear();
    if (auto checked = CheckBuildLevels(world, buildLevels); !checked) {
        return checked;
    }

    ErrorCode error = ErrorCode::None;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (error != ErrorCode::None || level == world.PersistentLevel()) {
            return;
        }

        auto pending = world.IsLevelPendingDestroy(level);
        auto instance = world.GetLevelInstanceGuid(level);
        auto asset = world.GetLevelAsset(level);
        if (!pending || !instance || !asset) {
            error = !pending ? pending.Error() : !instance ? instance.Error() : asset.Error();
            return;
        }

        if (pending.Value() || !(instance.Value() == Guid{})) {
            return;
        }

        const bool isInBuildSet = buildLevels.IsEmpty() || IsListed(buildLevels, level);
        const BakeLevel found{level, asset.Value(), level == world.MainLevel(), isInBuildSet};
        if (auto pushed = out.TryPushBack(found); !pushed) {
            error = pushed.Error();
        }
    });
    if (error != ErrorCode::None) {
        out.Clear();
        return Result<void>::Failure(error);
    }

    algo::Sort(out.View(), [](const BakeLevel& left, const BakeLevel& right) noexcept {
        return GuidLess(left.asset.value, right.asset.value);
    });
    return Result<void>::Success();
}

} // namespace rocks::bake_extract
