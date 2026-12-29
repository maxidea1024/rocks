#include <Renderer/RuntimeVirtualTextureUnsettledViews.h>

#include <RenderData/ViewDesc.h>
#include <Renderer/ReadbackRing.h>

// 바뀔 때만 그리는 view를 가상 텍스처가 자리 잡을 때까지 더 그리게 한다(Docs/Design/VirtualTexture
// 4.6절).
namespace rocks::render {

namespace {

// 페이지가 그려지지 않은 채 이만큼의 바퀴가 지나면 그만둔다.
constexpr uint32 UnsettledViewIdleLaps = 2;
// 이보다 오래 그리지 않은 view는 닫힌 것으로 본다(프레임).
constexpr uint64 UnsettledViewKeepFrames = 1024;

} // namespace

void RuntimeVirtualTextureUnsettledViews::Remove(ViewId view) noexcept {
    for (usize index = 0; index < views_.Size(); ++index) {
        if (views_[index].view == view) {
            (void)views_.TryRemoveAtSwap(index);
            return;
        }
    }
}

bool RuntimeVirtualTextureUnsettledViews::Note(const ViewDesc& view, bool hasSceneChanges,
                                               const RuntimeVirtualTextureProgress& progress,
                                               uint64 frame) noexcept {
    for (usize index = views_.Size(); index > 0; --index) {
        if (views_[index - 1].frame + UnsettledViewKeepFrames < frame) {
            (void)views_.TryRemoveAtSwap(index - 1);
        }
    }

    if (view.realtimeUpdate || view.id.IsNull() || progress.textures == 0) {
        Remove(view.id);
        return false;
    }

    const Camera camera{view.cameraLocation, view.cameraRotation, view.horizontalFov,
                        view.orthoWidth, view.renderSize};
    UnsettledView* entry = nullptr;
    for (UnsettledView& candidate : views_) {
        entry = candidate.view == view.id ? &candidate : entry;
    }

    if (entry == nullptr) {
        UnsettledView added;
        added.view = view.id;
        added.camera = camera;
        added.drawnPages = progress.drawnPages;
        if (!views_.TryPushBack(added)) {
            return false;
        }

        entry = &views_.Last();
    } else if (hasSceneChanges || !(entry->camera == camera)) {
        entry->camera = camera;
        entry->drawnFrames = 0;
        entry->idleFrames = 0;
    }

    ++entry->drawnFrames;
    entry->idleFrames = progress.drawnPages == entry->drawnPages ? entry->idleFrames + 1 : 0;
    entry->drawnPages = progress.drawnPages;
    entry->frame = frame;
    // 판은 readback의 고리만큼 늦게 온다.
    const uint32 lap = progress.feedbackLap + ReadbackRingSize;
    const bool isFinished = progress.isSettled && entry->drawnFrames >= lap;
    if (isFinished || entry->idleFrames >= lap * UnsettledViewIdleLaps) {
        Remove(view.id);
        return false;
    }

    return true;
}

} // namespace rocks::render
