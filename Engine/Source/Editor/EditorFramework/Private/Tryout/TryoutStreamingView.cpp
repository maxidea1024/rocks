#include "TryoutStreamingView.h"

#include <Core/Move.h>
#include <World/Streaming/StreamingSource.h>

// 조종을 놓은 화면의 카메라를 내는 스트리밍 소스다(Docs/Design/RocksStrata 54장 STD397).
namespace rocks::editor {

Optional<TryoutViewPoint> TryoutStreamingView::ViewPoint() const noexcept {
    if (viewports_ == nullptr) {
        return {};
    }

    if (viewports_->IsEjected()) {
        return viewports_->EjectedViewPoint();
    }

    return starting_ ? viewports_->StartingViewPoint() : Optional<TryoutViewPoint>();
}

Result<void>
TryoutStreamingView::AppendStreamingSources(Array<StreamingSource>& out) const noexcept {
    const Optional<TryoutViewPoint> point = ViewPoint();
    if (!point.HasValue()) {
        return Result<void>::Success();
    }

    // 나머지는 UE의 값과 같은 기본값이다: 켜진 셀까지 바라고 게임을 기다리게 하지 않는다.
    StreamingSource source(out.GetAllocator());
    source.location = point->location;
    source.rotation = point->rotation.ToQuaternion();
    return out.TryPushBack(Move(source));
}

ObjectHandle TryoutStreamingView::StreamingSourceOwner() const noexcept {
    return {};
}

bool TryoutStreamingView::ReplacesPlayerViews() const noexcept {
    return ViewPoint().HasValue();
}

} // namespace rocks::editor
