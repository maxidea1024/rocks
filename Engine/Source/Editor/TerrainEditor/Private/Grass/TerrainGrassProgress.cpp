// grass map 만들기의 배경 작업 표시(Docs/Design/Terrain 6.8.5절).
#include "TerrainGrassProgress.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainGrassText.h"

#include <Core/Move.h>
#include <Localization/Text.h>
#include <Progress/ProgressHub.h>

namespace rocks {

namespace {

constexpr TextLiteral GrassMapsLeftText =
    Loc("TerrainEditor.Grass.MapsLeft", "Building grass maps ({Remaining} left)");

} // namespace

TerrainGrassProgress::~TerrainGrassProgress() {
    End();
}

void TerrainGrassProgress::Update(usize remaining) noexcept {
    if (remaining == 0) {
        End();
        return;
    }

    if (!task_.IsValid()) {
        Begin();
        if (!task_.IsValid()) {
            return;
        }
    } else if (remaining == remaining_) {
        return;
    }

    total_ += remaining > remaining_ ? remaining - remaining_ : 0;
    remaining_ = remaining;
    // 허브가 닫히는 중이면 표시할 곳이 없다. 일은 그대로 한다.
    (void)task_.SetMessage(
        GrassMapsLeftText.Format({{"Remaining", static_cast<uint64>(remaining)}}));
    (void)task_.SetExternalProgress(ProgressShape::Count, 0.0, total_ - remaining, total_);
}

void TerrainGrassProgress::Begin() noexcept {
    const Text title(TerrainGrassBuildTitle);
    ProgressTaskDesc desc;
    desc.title = &title;
    desc.presentation = ProgressPresentation::Background;
    desc.cancel = ProgressCancel::NotCancellable;
    remaining_ = 0;
    total_ = 0;
    if (auto begun = ProgressHub::Get().Begin(desc)) {
        task_ = Move(begun.Value());
    }
}

void TerrainGrassProgress::End() noexcept {
    if (task_.IsValid()) {
        (void)task_.Finish(ProgressOutcome::Succeeded);
        task_ = ProgressTaskHandle();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
