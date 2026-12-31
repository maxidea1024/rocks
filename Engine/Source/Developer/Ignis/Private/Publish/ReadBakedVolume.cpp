#include "../IgnisAllocator.h"
#include "../Lightmap/ReadVolumeFile.h"
#include "../Lightmap/SplitBakedVolume.h"

#include <Core/Text/StringBuilder.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/ReadBakedVolume.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>

namespace rocks {

namespace ReadBakedVolume_cpp {

namespace {

// 파일의 잘못이면 CorruptData로 모은다.
Result<void> ReadParts(const BakeExtractResult& extracted, const ignis::BakeResultFile& result,
                       StringView path, BakedVolumeParts& out) noexcept {
    auto file = bake_publish::ReadVolumeFile(extracted.scene, result.sceneRevision, path);
    if (!file) {
        return Result<void>::Failure(file.Error());
    }

    if (file.Value().hash != result.volume.Value()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return bake_publish::SplitBakedVolume(extracted, file.Value().baked, out);
}

} // namespace

} // namespace ReadBakedVolume_cpp

Result<void> ReadBakedVolume(const BakeExtractResult& extracted,
                             const ignis::BakeResultFile& result, StringView outDirectory,
                             BakedVolumeParts& out,
                             Array<ignis::BakeRunDiagnostic>& diagnostics) noexcept {
    out = BakedVolumeParts();
    if (!result.volume.HasValue()) {
        return Result<void>::Success();
    }

    auto path = TryFormat(detail::IgnisAllocator(), "{}/{}/{}", outDirectory,
                          ignis::BakeAllocationFolderName, ignis::BakeVolumeFileName);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto read = ReadBakedVolume_cpp::ReadParts(extracted, result, path.Value().View(), out);
    if (read) {
        return read;
    }

    out = BakedVolumeParts();
    if (read.Error() == ErrorCode::CorruptData) {
        ignis::BakeRunDiagnostic diagnostic;
        diagnostic.code = IgnisDiagnosticCode::ResultChecksumMismatch;
        diagnostic.severity = IgnisDiagnosticSeverity::Error;
        if (!diagnostics.TryPushBack(diagnostic)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return read;
}

} // namespace rocks
