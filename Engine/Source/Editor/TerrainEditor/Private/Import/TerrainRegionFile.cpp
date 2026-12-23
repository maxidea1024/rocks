// Copy/Paste 상자의 높이 파일(Docs/Design/Terrain 8.9.8절 "상자의 파일").
#include "TerrainRegionFile.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditText.h"
#include "../TerrainEditorLog.h"
#include "TerrainHeightReading.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <TerrainTools/Files/TerrainHeightFileFormat.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionHeights.h>

namespace rocks {

void TerrainRegionFile::Note(ui::NoticeKind kind, Text&& message) noexcept {
    notice_ = TerrainEditNotice{.kind = kind, .message = Move(message)};
}

Optional<TerrainEditNotice> TerrainRegionFile::Notice() const noexcept {
    if (writer_.IsWriting()) {
        return TerrainEditNotice{.kind = ui::NoticeKind::Info,
                                 .message =
                                     TerrainExportingText(TerrainFileDisplayName(writer_.Path()))};
    }

    if (reader_.IsReading()) {
        return TerrainEditNotice{.kind = ui::NoticeKind::Info, .message = TerrainReadingText()};
    }

    return notice_ ? Optional<TerrainEditNotice>(TerrainEditNotice{
                         .kind = notice_->kind, .message = notice_->message.Clone()})
                   : Optional<TerrainEditNotice>();
}

// --- 읽기

void TerrainRegionFile::StartReading(StringView path, TerrainHeightFormatRef format) noexcept {
    ROCKS_ASSERT(!IsBusy());
    notice_ = {};
    if (auto started = reader_.Start(path, false, Move(format)); !started) {
        Log::Error(LogTerrainEditor, "Reading the heightmap file {File} could not start: {Error}",
                   path, ErrorCodeName(started.Error()));
        Note(ui::NoticeKind::Error, TerrainImportFailedText());
    }
}

bool TerrainRegionFile::FinishReading() noexcept {
    if (!reader_.Update()) {
        return false;
    }

    const TerrainFileReport& report = reader_.Reading()->report;
    if (!report.IsError()) {
        return true;
    }

    Note(ui::NoticeKind::Error, report.message.Clone());
    reader_.Clear();
    return false;
}

Result<SharedPtr<const TerrainRegionClip>>
TerrainRegionFile::MakeClip(const Vec3d& size) const noexcept {
    const TerrainHeightReading* reading = reader_.Reading();
    ROCKS_ASSERT(reading != nullptr);
    return MakeTerrainRegionClip(reading->image, size);
}

void TerrainRegionFile::EndReading(bool isKept) noexcept {
    const TerrainHeightReading* reading = reader_.Reading();
    ROCKS_ASSERT(reading != nullptr);
    if (!isKept) {
        Note(ui::NoticeKind::Error, TerrainImportFailedText());
    } else if (reading->report.outcome == TerrainFileOutcome::Warning) {
        Note(ui::NoticeKind::Warning, reading->report.message.Clone());
    } else {
        Note(ui::NoticeKind::Info,
             TerrainImportedText(TerrainFileDisplayName(reading->path.View())));
    }

    // 큰 값을 붙들지 않는다.
    reader_.Clear();
}

void TerrainRegionFile::Forget() noexcept {
    if (reader_.IsReading()) {
        reader_.Clear();
    }

    notice_ = {};
}

// --- 쓰기

void TerrainRegionFile::StartWriting(StringView path, TerrainHeightFormatRef format,
                                     const TerrainRegionClip& clip) noexcept {
    ROCKS_ASSERT(!IsBusy());
    notice_ = {};
    if (!format || !format->CanWrite()) {
        Note(ui::NoticeKind::Warning, TerrainExportFormatText());
        return;
    }

    TerrainHeightImage image;
    auto started = ReadTerrainRegionHeights(clip, image);
    if (started) {
        started = writer_.Start(path, Move(format), Move(image));
    }

    if (!started) {
        Log::Error(LogTerrainEditor, "The copied heights could not be written to {File}: {Error}",
                   path, ErrorCodeName(started.Error()));
        Note(ui::NoticeKind::Error, TerrainExportFailedText());
    }
}

void TerrainRegionFile::LogWriting() const noexcept {
    if (writer_.Report().IsError()) {
        Log::Error(LogTerrainEditor, "The copied heights could not be written to {File}: {Error}",
                   writer_.Path(), ErrorCodeName(writer_.Report().error));
    }
}

bool TerrainRegionFile::UpdateWriting(bool isShown) noexcept {
    if (!writer_.Update()) {
        return false;
    }

    LogWriting();
    const TerrainFileReport& report = writer_.Report();
    if (!isShown) {
        return true;
    }

    if (report.outcome == TerrainFileOutcome::Success) {
        Note(ui::NoticeKind::Info, TerrainExportedText(TerrainFileDisplayName(writer_.Path())));
    } else {
        Note(report.IsError() ? ui::NoticeKind::Error : ui::NoticeKind::Warning,
             report.message.Clone());
    }

    return true;
}

void TerrainRegionFile::Stop() noexcept {
    reader_.Clear();
    if (writer_.Finish()) {
        LogWriting();
    }

    notice_ = {};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
