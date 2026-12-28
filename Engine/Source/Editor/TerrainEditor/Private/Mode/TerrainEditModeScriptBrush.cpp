// 지형 편집 모드의 스크립트 brush(Docs/Design/Terrain 18.10절): 놓기, 고르기, 알림.
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../ScriptBrush/TerrainScriptBrushChoice.h"
#include "../ScriptBrush/TerrainScriptBrushEditing.h"
#include "../ScriptBrush/TerrainScriptBrushLabel.h"
#include "../ScriptBrush/TerrainScriptBrushList.h"
#include "../ScriptBrush/TerrainScriptBrushText.h"
#include "../TerrainEditorLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Platform/Clock.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainBrushFailure.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <World/World.h>

namespace rocks {

namespace {

// 단 하나가 이만큼 걸리면 알린다. 처음 쓰는 머티리얼의 셰이더를 컴파일할 때다.
constexpr uint64 ScriptBrushSlowNanoseconds = 1'000'000'000;

} // namespace

Result<void> TerrainEditMode::MakeScriptBrushes() noexcept {
    auto brushes = UniquePtr<TerrainScriptBrushEditing>::TryMake(
        allocator_, *target_, levelDocument_->Selection(), MakeRunnerCalls());
    auto list = UniquePtr<TerrainScriptBrushList>::TryMake(allocator_, *target_);
    if (!brushes || !list) {
        return Result<void>::Failure(!brushes ? brushes.Error() : list.Error());
    }

    scriptBrushes_ = Move(brushes.Value());
    scriptBrushList_ = Move(list.Value());
    return Result<void>::Success();
}

TerrainEditBlock TerrainEditMode::ScriptBrushBlock() const noexcept {
    const TerrainEditBlock layer = LayerBlock();
    if (layer == TerrainEditBlock::NoLayer || layer == TerrainEditBlock::LayerHidden ||
        layer == TerrainEditBlock::LayerLocked) {
        return layer;
    }

    // 붓으로 고칠 수 없는 종류도 brush는 받을 수 있다.
    const auto accepts = target_->GetWorld().With<TerrainEditLayer>(
        target_->EditLayerObject(),
        [](TerrainEditLayer& value) noexcept { return value.SupportsScriptBrushes(); });
    return accepts && accepts.Value() ? TerrainEditBlock::None
                                      : TerrainEditBlock::LayerRefusesBrushes;
}

// --- 놓기

TypeId TerrainEditMode::ScriptBrushClass() const noexcept {
    auto borrow = document_->Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(settings.Error()));
        return {};
    }

    return settings.Value()->scriptBrush.Id();
}

bool TerrainEditMode::PressScriptBrush(const editor::EditorViewportProjection& projection,
                                       const Vec2d& pixel) noexcept {
    const TerrainEditBlock block = Block();
    const TypeId type = ScriptBrushClass();
    if (type == TypeId{} || (block != TerrainEditBlock::None && !IsTerrainToolBlock(block))) {
        return false;
    }

    const Ray<double> ray = projection.PixelToRay(pixel);
    const Optional<TerrainToolHit> hit = target_->HitSurface(ray);
    if (!hit) {
        return false;
    }

    if (block != TerrainEditBlock::None) {
        press_ = Press::Blocked;
        blocked_ = block;
        return true;
    }

    // 뗄 때까지의 끌기는 새 brush를 움직이지 않는다.
    press_ = Press::Ignored;
    if (!scriptBrushes_->Place(type, ray.origin + ray.direction * hit->distance).IsNull()) {
        if (auto cleared = document_->PlaceScriptBrush({}); !cleared) {
            Log::Warning(LogTerrainEditor, "The script brush class could not be cleared: {Error}",
                         ErrorCodeName(cleared.Error()));
        }
    }

    return true;
}

// --- 고르기

bool TerrainEditMode::IsScriptBrush(ObjectHandle actor) const noexcept {
    // 다른 타입이거나 사라진 Actor면 실패한다.
    return target_->GetWorld().With<TerrainBrush>(actor, [](TerrainBrush&) noexcept {}).IsOk();
}

bool TerrainEditMode::SelectsOnlyScriptBrushes() const noexcept {
    const Span<const ObjectHandle> selected = levelDocument_->Selection().Elements();
    for (const ObjectHandle each : selected) {
        if (!IsScriptBrush(each)) {
            return false;
        }
    }

    return !selected.IsEmpty();
}

void TerrainEditMode::SelectScriptBrush(ObjectHandle brush) noexcept {
    if (SetTool(TerrainToolKind::ScriptBrush)) {
        scriptBrushes_->Select(brush);
    }
}

bool TerrainEditMode::IsScriptBrushSelected(ObjectHandle brush) const noexcept {
    return levelDocument_->Selection().Contains(brush);
}

void TerrainEditMode::ReleaseScriptBrushes() noexcept {
    Array<ObjectHandle> brushes(TerrainAllocator());
    auto released = Result<void>::Success();
    for (const ObjectHandle each : levelDocument_->Selection().Elements()) {
        if (released && IsScriptBrush(each)) {
            released = brushes.TryPushBack(each);
        }
    }

    if (released && brushes.IsEmpty()) {
        return;
    }

    if (released) {
        auto removed = levelDocument_->Selection().Apply(
            {.mode = editor::SelectionMode::Remove, .handles = brushes.View()});
        released = removed ? Result<void>::Success() : Result<void>::Failure(removed.Error());
    }

    if (!released) {
        Log::Warning(LogTerrainEditor, "The script brushes could not be deselected: {Error}",
                     ErrorCodeName(released.Error()));
    }
}

// --- 알림

void TerrainEditMode::SetClock(Clock clock) noexcept {
    clock_ = clock;
}

bool TerrainEditMode::IsScriptBrushSlow() const noexcept {
    TerrainEditorMerge* const merge = target_ ? target_->Merge() : nullptr;
    const uint64 startedAt = merge != nullptr ? merge->Brushes().RunStartedAt() : 0;
    if (startedAt == 0) {
        return false;
    }

    const uint64 now = clock_ != nullptr ? clock_() : platform::MonotonicNanoseconds();
    return now > startedAt && now - startedAt > ScriptBrushSlowNanoseconds;
}

bool TerrainEditMode::HasChangedScriptBrushes() const noexcept {
    TerrainEditorMerge* const merge = target_ ? target_->Merge() : nullptr;
    return merge != nullptr && (merge->Brushes().StatusSerial() != shownBrushSerial_ ||
                                IsScriptBrushSlow() != showsSlowBrush_);
}

void TerrainEditMode::NoteScriptBrushes() noexcept {
    TerrainEditorMerge* const merge = target_->Merge();
    shownBrushSerial_ = merge != nullptr ? merge->Brushes().StatusSerial() : 0;
    showsSlowBrush_ = IsScriptBrushSlow();
    modes_.RequestUpdate();
}

Optional<TerrainEditNotice> TerrainEditMode::ScriptBrushNotice() const noexcept {
    using Notice = TerrainEditNotice;
    TerrainEditorMerge* const merge = target_->Merge();
    if (merge == nullptr) {
        return {};
    }

    const Span<const TerrainBrushFailure> failures = merge->Brushes().Failures();
    if (!failures.IsEmpty()) {
        // 어느 brush인지 모르는 실패와 사라진 brush의 실패는 수로 알린다.
        String label(TerrainAllocator());
        const bool isNamed =
            failures.Size() == 1 && !failures[0].brush.IsNull() &&
            ReadTerrainActorLabel(target_->GetWorld(), failures[0].brush, label).IsOk();
        return Notice{.kind = ui::NoticeKind::Error,
                      .message =
                          isNamed ? TerrainScriptBrushFailedText(label.View(), failures[0].reason)
                                  : TerrainScriptBrushesFailedText(failures.Size())};
    }

    if (IsScriptBrushSlow()) {
        return Notice{.kind = ui::NoticeKind::Info, .message = TerrainScriptBrushesUpdatingText()};
    }

    // 읽지 못한 까닭은 병합이 로그에 남긴다.
    const usize unassigned = merge->BrushBindings().UnassignedCount();
    return unassigned != 0
               ? Optional<Notice>(Notice{.kind = ui::NoticeKind::Warning,
                                         .message = TerrainUnassignedScriptBrushesText(unassigned)})
               : Optional<Notice>();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
