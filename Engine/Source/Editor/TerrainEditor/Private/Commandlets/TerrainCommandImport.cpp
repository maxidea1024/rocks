// terrain-import가 가져올 파일들(Docs/Design/Terrain 8.9.8절 명령줄, 8.10.6절 TN8e4).
#include "TerrainCommandImport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditText.h"
#include "TerrainCommandReport.h"
#include "TerrainCommandTarget.h"
#include "TerrainImportOptions.h"

#include <Core/Move.h>
#include <Localization/Text.h>
#include <Platform/File.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainFileReport.h>

namespace rocks {

namespace {

// report의 까닭이나 주의를 쓴다. weight 파일은 여럿이라 파일 이름을 앞에 붙인다.
Result<int32> ReportCommandWeight(const TerrainCommandReport& report,
                                  const TerrainWeightReading& reading) noexcept {
    using Printed = Result<int32>;
    if (reading.report.outcome == TerrainFileOutcome::Success) {
        return Printed::Success(TerrainCommandReport::Success);
    }

    const Text text = TerrainFileReasonText(TerrainFileDisplayName(reading.path.View()),
                                            reading.report.message.Clone());
    if (reading.report.IsError()) {
        return report.FailedText(text);
    }

    auto noted = report.NoteText(text);
    return noted ? Printed::Success(TerrainCommandReport::Success)
                 : Printed::Failure(noted.Error());
}

bool HasCommandEnded(const Result<int32>& step) noexcept {
    return !step || step.Value() != TerrainCommandReport::Success;
}

} // namespace

Result<int32> TerrainCommandImport::Open(const TerrainCommandReport& report,
                                         const TerrainImportOptions& options,
                                         const TerrainFileFormatRegistry& formats) noexcept {
    usesHeights_ = !options.file.IsEmpty();
    if (usesHeights_) {
        heights_.flipY = options.flipY;
        if (auto copied = heights_.path.TryAssign(options.file); !copied) {
            return Result<int32>::Failure(copied.Error());
        }

        heights_.Open(platform::PhysicalFileSystem(), formats.FindHeight(options.file));
        if (heights_.report.IsError()) {
            return report.FailedText(heights_.report.message);
        }
    }

    for (const TerrainCommandPair& weight : options.weights) {
        TerrainWeightReading reading;
        reading.flipY = options.flipY;
        if (auto copied = reading.path.TryAssign(weight.value); !copied) {
            return Result<int32>::Failure(copied.Error());
        }

        reading.Open(platform::PhysicalFileSystem(), formats.FindWeight(weight.value));
        if (reading.report.IsError()) {
            return ReportCommandWeight(report, reading);
        }

        if (auto kept = weights_.TryPushBack(Move(reading)); !kept) {
            return Result<int32>::Failure(kept.Error());
        }
    }

    return Result<int32>::Success(TerrainCommandReport::Success);
}

Result<int32> TerrainCommandImport::ChooseLayers(const TerrainCommandReport& report,
                                                 const TerrainImportOptions& options,
                                                 const TerrainCommandTarget& target) noexcept {
    for (usize index = 0; index < weights_.Size(); ++index) {
        TerrainWeightImport import{.layerInfo = {}, .image = &weights_[index].image};
        auto found = target.FindPaintLayer(report, options.weights[index].key, import.layerInfo);
        if (HasCommandEnded(found)) {
            return found;
        }

        if (auto kept = imports_.TryPushBack(import); !kept) {
            return Result<int32>::Failure(kept.Error());
        }
    }

    return Result<int32>::Success(TerrainCommandReport::Success);
}

Result<int32> TerrainCommandImport::Read(const TerrainCommandReport& report,
                                         const TerrainFileSize& terrain) noexcept {
    size_ = terrain;
    if (usesHeights_) {
        heights_.Read(platform::PhysicalFileSystem(), terrain);
        if (heights_.report.IsError()) {
            return report.FailedText(heights_.report.message);
        }

        if (heights_.report.outcome == TerrainFileOutcome::Warning) {
            if (auto noted = report.NoteText(heights_.report.message); !noted) {
                return Result<int32>::Failure(noted.Error());
            }
        }

        size_ = heights_.image.size;
    }

    for (usize index = 0; index < weights_.Size(); ++index) {
        TerrainWeightReading& reading = weights_[index];
        reading.Read(platform::PhysicalFileSystem(), size_);
        if (auto reported = ReportCommandWeight(report, reading); HasCommandEnded(reported)) {
            return reported;
        }

        if (index == 0 && !usesHeights_) {
            size_ = reading.image.size;
        }

        if (!(reading.image.size == size_)) {
            return report.FailedText(
                TerrainFileReasonText(TerrainFileDisplayName(reading.path.View()),
                                      TerrainImportMismatchText(reading.image.size, size_)));
        }
    }

    return Result<int32>::Success(TerrainCommandReport::Success);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
