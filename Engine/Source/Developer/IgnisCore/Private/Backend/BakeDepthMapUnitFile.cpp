#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>

#include <Core/Math/Float16.h>

#include "BakeFileArchive.h"
#include "BakeUnitBodySize.h"
#include "BakeUnitFrame.h"

namespace rocks::ignis {

namespace BakeDepthMapUnitFile_cpp {

constexpr usize MatrixValues = 16;
static_assert(BakeDepthMatrixBytes == MatrixValues * sizeof(double));

// 0에서 1까지의 half float은 bit의 크기 순서가 값의 순서와 같다.
bool IsValidDepth(uint16 bits) noexcept {
    constexpr uint16 One = 0x3c00;
    return bits <= One;
}

bool IsValid(const BakeDepthMapUnitData& data) noexcept {
    if (data.depths.Size() != data.unit.rect.TexelCount() || !data.worldToLight.IsFinite()) {
        return false;
    }

    for (const uint16 depth : data.depths) {
        if (!IsValidDepth(depth)) {
            return false;
        }
    }

    return true;
}

ErrorCode ReadBody(BakeFileReader& reader, BakeDepthMapUnitData& out) noexcept {
    for (double& value : out.worldToLight.m) {
        value = reader.F64();
    }

    if (reader.Failed() || !out.worldToLight.IsFinite()) {
        return ErrorCode::CorruptData;
    }

    if (!out.depths.TryResize(out.unit.rect.TexelCount())) {
        return ErrorCode::OutOfMemory;
    }

    for (uint16& depth : out.depths) {
        depth = reader.U16();
        if (reader.Failed() || !IsValidDepth(depth)) {
            return ErrorCode::CorruptData;
        }
    }

    return reader.AtEnd() ? ErrorCode::None : ErrorCode::CorruptData;
}

} // namespace BakeDepthMapUnitFile_cpp

Result<ContentHash> WriteBakeDepthMapUnitFile(const BakeUnitFileHeader& header,
                                              const BakeDepthMapUnitData& data,
                                              Array<uint8>& out) noexcept {
    using namespace BakeDepthMapUnitFile_cpp;
    if (header.unit != data.unit || header.unit.kind != BakeWorkUnitKind::ShadowDepthMap ||
        !IsValidBakeUnitHeader(header) || !IsValid(data)) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    BakeFileWriter body(out.GetAllocator());
    if (auto reserved = body.Reserve(BakeDepthMatrixBytes + data.depths.Size() * sizeof(uint16));
        !reserved) {
        return Result<ContentHash>::Failure(reserved.Error());
    }

    for (const double value : data.worldToLight.m) {
        body.F64(value);
    }

    for (const uint16 depth : data.depths) {
        body.U16(depth);
    }

    return body.Error() == ErrorCode::None
               ? WriteBakeUnitFrame(BakeUnitPreamble{.header = header}, body.View(), out)
               : Result<ContentHash>::Failure(body.Error());
}

Result<BakeDepthMapUnitFile> ReadBakeDepthMapUnitFile(Span<const uint8> bytes,
                                                      Allocator& allocator) noexcept {
    auto preamble = ReadBakeUnitPreamble(bytes);
    if (!preamble) {
        return Result<BakeDepthMapUnitFile>::Failure(preamble.Error());
    }

    auto body = ReadBakeUnitFrame(bytes, BakeWorkUnitKind::ShadowDepthMap,
                                  MaxBakeUnitBodyBytes(preamble.Value().header, 0), allocator);
    if (!body) {
        return Result<BakeDepthMapUnitFile>::Failure(body.Error());
    }

    BakeDepthMapUnitFile out(allocator);
    out.header = body.Value().preamble.header;
    out.hash = body.Value().hash;
    out.data.unit = out.header.unit;
    BakeFileReader reader(body.Value().bytes.View());
    const ErrorCode error = BakeDepthMapUnitFile_cpp::ReadBody(reader, out.data);
    return error == ErrorCode::None
               ? Result<BakeDepthMapUnitFile>::Success(static_cast<BakeDepthMapUnitFile&&>(out))
               : Result<BakeDepthMapUnitFile>::Failure(error);
}

} // namespace rocks::ignis
