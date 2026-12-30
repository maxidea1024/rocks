#include <Core/Assert.h>
#include <World/Streaming/IStreamingCellLocator.h>
#include <World/World.h>

// 자리의 스트리밍 셀을 묻는 자리다(Docs/Design/GameNetworking 7.29절).
namespace rocks {

Result<void> World::SetStreamingCellLocator(IStreamingCellLocator* locator) noexcept {
    if (locator != nullptr && streamingCellLocator_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    streamingCellLocator_ = locator;
    return Result<void>::Success();
}

Result<void> World::AppendStreamingCellLevels(const Vec3d& place,
                                              Array<ObjectHandle>& out) const noexcept {
    ROCKS_ASSERT(place.IsFinite());
    return streamingCellLocator_ != nullptr ? streamingCellLocator_->AppendCellLevelsAt(place, out)
                                            : Result<void>::Success();
}

} // namespace rocks
