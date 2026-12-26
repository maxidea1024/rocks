// Copy/Paste 상자의 높이와 weight 파일(Docs/Design/Terrain 8.9.8절 "상자의 파일", 8.10.6절 TN8e4).
#include "TerrainRegionFile.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditText.h"
#include "../TerrainEditorLog.h"
#include "TerrainExportFiles.h"
#include "TerrainExportPath.h"
#include "TerrainExportProblem.h"
#include "TerrainRegionExport.h"
#include "TerrainSampleReading.h"

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionHeights.h>
#include <TerrainTools/Region/TerrainRegionLayerImage.h>

namespace rocks {

namespace {

// 칠 layer의 파일은 여럿이라 까닭 앞에 파일 이름을 붙인다.
Text RegionLayerFileText(const TerrainTransferSelection::Layer& layer, Text&& reason) noexcept {
    return TerrainFileReasonText(TerrainFileDisplayName(layer.file.View()), Move(reason));
}

} // namespace

void TerrainRegionFile::Note(ui::NoticeKind kind, Text&& message) noexcept {
    notice_ = TerrainEditNotice{.kind = kind, .message = Move(message)};
}

Optional<TerrainEditNotice> TerrainRegionFile::Notice() const noexcept {
    if (writer_.IsWriting()) {
        return TerrainEditNotice{.kind = ui::NoticeKind::Info,
                                 .message = TerrainExportingText(
                                     TerrainFileDisplayName(writer_.Path()), writer_.Count())};
    }

    if (IsReading()) {
        return TerrainEditNotice{.kind = ui::NoticeKind::Info, .message = TerrainReadingText()};
    }

    return notice_ ? Optional<TerrainEditNotice>(TerrainEditNotice{
                         .kind = notice_->kind, .message = notice_->message.Clone()})
                   : Optional<TerrainEditNotice>();
}

// --- 읽기

void TerrainRegionFile::DropReading() noexcept {
    // 큰 값을 붙들지 않는다.
    heights_.Clear();
    weights_.Clear();
    wanted_ = {};
}

void TerrainRegionFile::FailReading(Text&& reason) noexcept {
    Note(ui::NoticeKind::Error, Move(reason));
    DropReading();
}

void TerrainRegionFile::StartReading(TerrainTransferSelection&& wanted) noexcept {
    ROCKS_ASSERT(!IsBusy() && wanted.usesHeightmap && wanted.HasEveryFile());
    notice_ = {};
    wanted_ = Move(wanted);
    const StringView path = wanted_.heightmapFile.View();
    if (auto started = heights_.Start(path, false, formats_.FindHeight(path)); !started) {
        Log::Error(LogTerrainEditor, "Reading the heightmap file {File} could not start: {Error}",
                   path, ErrorCodeName(started.Error()));
        FailReading(TerrainImportFailedText());
    }
}

bool TerrainRegionFile::FinishReading() noexcept {
    if (heights_.Update()) {
        return TakeHeights();
    }

    return weights_.Update() && !weights_.IsLoading() && CheckWeights();
}

bool TerrainRegionFile::TakeHeights() noexcept {
    const TerrainHeightReading& reading = *heights_.Reading();
    if (reading.report.IsError()) {
        FailReading(reading.report.message.Clone());
        return false;
    }

    if (wanted_.layers.IsEmpty()) {
        return true;
    }

    Array<TerrainWeightReader::Request> requests(TerrainAllocator());
    auto started = requests.TryReserve(wanted_.layers.Size());
    for (usize index = 0; started && index < wanted_.layers.Size(); ++index) {
        const TerrainTransferSelection::Layer& layer = wanted_.layers[index];
        started = requests.TryPushBack({.layer = layer.name, .path = layer.file.View()});
    }

    if (started) {
        started = weights_.Load(requests.View(), false, formats_, reading.image.size);
    }

    if (!started) {
        Log::Error(LogTerrainEditor, "Reading the layer files could not start: {Error}",
                   ErrorCodeName(started.Error()));
        FailReading(TerrainImportFailedText());
    }

    return false;
}

bool TerrainRegionFile::CheckWeights() noexcept {
    const TerrainFileSize& size = heights_.Reading()->image.size;
    for (const TerrainTransferSelection::Layer& layer : wanted_.layers) {
        const TerrainWeightReading* reading = weights_.Loaded(layer.name);
        if (reading == nullptr) {
            FailReading(TerrainImportFailedText());
            return false;
        }

        if (reading->report.IsError()) {
            FailReading(RegionLayerFileText(layer, reading->report.message.Clone()));
            return false;
        }

        if (!(reading->image.size == size)) {
            FailReading(
                RegionLayerFileText(layer, TerrainImportMismatchText(reading->image.size, size)));
            return false;
        }
    }

    return true;
}

Result<SharedPtr<const TerrainRegionClip>>
TerrainRegionFile::MakeClip(const Vec3d& size) const noexcept {
    const TerrainHeightReading* reading = heights_.Reading();
    ROCKS_ASSERT(reading != nullptr);
    Array<TerrainRegionLayerImage> layers(TerrainAllocator());
    for (const TerrainTransferSelection::Layer& layer : wanted_.layers) {
        // FinishReading이 모두 읽었음을 보았다.
        if (auto added = layers.TryPushBack(
                {.layerInfo = layer.layerInfo, .image = &weights_.Loaded(layer.name)->image});
            !added) {
            return Result<SharedPtr<const TerrainRegionClip>>::Failure(added.Error());
        }
    }

    return MakeTerrainRegionClip(reading->image, size, layers.View());
}

Text TerrainRegionFile::ReadingWarning() const noexcept {
    const TerrainFileReport& heights = heights_.Reading()->report;
    if (heights.outcome == TerrainFileOutcome::Warning) {
        return heights.message.Clone();
    }

    for (const TerrainTransferSelection::Layer& layer : wanted_.layers) {
        const TerrainFileReport& report = weights_.Loaded(layer.name)->report;
        if (report.outcome == TerrainFileOutcome::Warning) {
            return RegionLayerFileText(layer, report.message.Clone());
        }
    }

    return {};
}

void TerrainRegionFile::EndReading(bool isKept) noexcept {
    ROCKS_ASSERT(heights_.Reading() != nullptr);
    if (!isKept) {
        FailReading(TerrainImportFailedText());
        return;
    }

    Text warning = ReadingWarning();
    if (warning.IsEmpty()) {
        Note(ui::NoticeKind::Info,
             TerrainImportedText(TerrainFileDisplayName(wanted_.FirstFile()), wanted_.Count()));
    } else {
        Note(ui::NoticeKind::Warning, Move(warning));
    }

    DropReading();
}

void TerrainRegionFile::Forget() noexcept {
    // 다 읽어 복사본으로 삼는 중이면 EndReading이 버린다.
    if (IsReading()) {
        DropReading();
    }

    notice_ = {};
}

// --- 쓰기

Result<void> TerrainRegionFile::ListFiles(const TerrainRegionExport& wanted,
                                          TerrainExportFiles& files) const noexcept {
    for (const TerrainRegionExport::Item& item : wanted.items) {
        auto added = item.layerInfo.IsNull() ? files.AddHeights(item.path.View(), formats_)
                                             : files.AddWeights(item.path.View(), formats_);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void TerrainRegionFile::StartWriting(const TerrainRegionExport& wanted,
                                     const TerrainRegionClip& clip) noexcept {
    ROCKS_ASSERT(!IsBusy());
    notice_ = {};
    TerrainExportFiles files;
    auto started = ListFiles(wanted, files);
    if (started) {
        const auto problem = CheckTerrainExport(files);
        if (problem && problem.Value() != TerrainExportProblem::None) {
            Note(ui::NoticeKind::Warning, TerrainExportProblemText(problem.Value()));
            return;
        }

        started = problem ? Result<void>::Success() : Result<void>::Failure(problem.Error());
    }

    for (usize index = 0; started && index < files.heights.Size(); ++index) {
        started = ReadTerrainRegionHeights(clip, files.heights[index].image);
    }

    // files.weights는 wanted의 칠 layer와 차례가 같다.
    usize weight = 0;
    for (usize index = 0; started && index < wanted.items.Size(); ++index) {
        const AssetId& layerInfo = wanted.items[index].layerInfo;
        if (!layerInfo.IsNull()) {
            started = ReadTerrainRegionWeights(clip, layerInfo, files.weights[weight].image);
            ++weight;
        }
    }

    if (started) {
        started = writer_.Start(Move(files));
    }

    if (!started) {
        Log::Error(LogTerrainEditor, "The copied data could not be written: {Error}",
                   ErrorCodeName(started.Error()));
        Note(ui::NoticeKind::Error, TerrainExportFailedText());
    }
}

void TerrainRegionFile::RefuseSharedLayerInfo() noexcept {
    Note(ui::NoticeKind::Warning,
         TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal::LayerInfoInUse));
}

void TerrainRegionFile::RefuseChangedClip() noexcept {
    Note(ui::NoticeKind::Warning, TerrainRegionExportChangedText());
}

bool TerrainRegionFile::UpdateWriting(bool isShown) noexcept {
    if (!writer_.Update()) {
        return false;
    }

    // 쓰지 못한 까닭은 writer_가 로그에 남겼다.
    const TerrainFileReport& report = writer_.Report();
    if (!isShown) {
        return true;
    }

    if (report.outcome == TerrainFileOutcome::Success) {
        Note(ui::NoticeKind::Info,
             TerrainExportedText(TerrainFileDisplayName(writer_.Path()), writer_.Count()));
    } else {
        Note(report.IsError() ? ui::NoticeKind::Error : ui::NoticeKind::Warning,
             report.message.Clone());
    }

    return true;
}

void TerrainRegionFile::Stop() noexcept {
    DropReading();
    (void)writer_.Finish();
    notice_ = {};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
