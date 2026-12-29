#include "../IgnisAllocator.h"

#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/ReadBakedDepthMaps.h>
#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/File.h>

namespace rocks {

namespace ReadBakedDepthMaps_cpp {

namespace {

// 파일의 잘못이면 CorruptData로 모은다.
Result<ignis::BakeDepthMapUnitData> ReadUnit(StringView path, const ignis::BakeWorkUnit& unit,
                                             const ignis::BakeResultFile& result,
                                             uint32 lightCount) noexcept {
    using Data = Result<ignis::BakeDepthMapUnitData>;
    Allocator& allocator = detail::IgnisAllocator();
    ignis::BakeUnitFileHeader expected;
    expected.unit = unit;
    Array<uint8> bytes(allocator);
    bool isFound = false;
    if (auto read =
            ReadWholeFile(platform::PhysicalFileSystem(), path,
                          ignis::MaxBakeUnitFileBytes(expected, lightCount), bytes, isFound);
        !read || !isFound) {
        return Data::Failure(!read && read.Error() == ErrorCode::OutOfMemory
                                 ? ErrorCode::OutOfMemory
                                 : ErrorCode::CorruptData);
    }

    auto file = ignis::ReadBakeDepthMapUnitFile(bytes.View(), allocator);
    if (!file) {
        return Data::Failure(file.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                    : ErrorCode::CorruptData);
    }

    const ignis::BakeUnitFileHeader& header = file.Value().header;
    if (header.sceneRevision != result.sceneRevision || header.unit != unit) {
        return Data::Failure(ErrorCode::CorruptData);
    }

    return Data::Success(Move(file.Value().data));
}

} // namespace

} // namespace ReadBakedDepthMaps_cpp

Result<void> ReadBakedDepthMaps(const BakeExtractResult& extracted,
                                const ignis::BakeResultFile& result, StringView outDirectory,
                                Array<ignis::BakeDepthMapUnitData>& out,
                                Array<ignis::BakeRunDiagnostic>& diagnostics) noexcept {
    using namespace ReadBakedDepthMaps_cpp;
    out.Clear();
    Allocator& allocator = detail::IgnisAllocator();
    // 볼륨 단위는 마지막이라 벽돌 수가 깊이 맵의 번호를 바꾸지 않는다.
    auto units = ignis::ListBakeWorkUnits(extracted.scene, 0, allocator);
    if (!units) {
        return Result<void>::Failure(units.Error());
    }

    const auto lightCount = static_cast<uint32>(extracted.scene.lights.Size());
    for (const ignis::BakeWorkUnit& unit : units.Value()) {
        if (unit.kind != ignis::BakeWorkUnitKind::ShadowDepthMap) {
            continue;
        }

        auto name = ignis::BakeUnitFileName(unit.index, allocator);
        if (!name) {
            out.Clear();
            return Result<void>::Failure(name.Error());
        }

        auto path = TryFormat(allocator, "{}/{}/{}", outDirectory, ignis::BakeUnitFolderName,
                              name.Value().View());
        if (!path) {
            out.Clear();
            return Result<void>::Failure(path.Error());
        }

        auto data = ReadUnit(path.Value().View(), unit, result, lightCount);
        ErrorCode error = data ? ErrorCode::None : data.Error();
        if (error == ErrorCode::CorruptData) {
            ignis::BakeRunDiagnostic diagnostic;
            diagnostic.code = IgnisDiagnosticCode::ResultChecksumMismatch;
            diagnostic.severity = IgnisDiagnosticSeverity::Error;
            error = diagnostics.TryPushBack(diagnostic) ? error : ErrorCode::OutOfMemory;
        }

        if (error == ErrorCode::None && !out.TryPushBack(Move(data.Value()))) {
            error = ErrorCode::OutOfMemory;
        }

        if (error != ErrorCode::None) {
            out.Clear();
            return Result<void>::Failure(error);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
