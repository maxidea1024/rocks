// 글꼴 자료로 FreeType face를 연다(Docs/Design/Font 13.4절).
#include "FreeTypeStream.h"

#include "FreeTypeErrors.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::text::detail {

namespace {

inline constexpr LogCategory LogTextLayoutStream{"TextLayoutBackend"};

// FT_Stream_IoFunc이다. count 0은 자리 옮기기라 0이 아닌 값이 오류고, 그 밖에는 읽은 byte 수다.
// 파일 끝을 넘는 읽기는 손상된 글꼴이 부른 것이라 자료 오류로 치지 않고 짧게 돌려준다.
unsigned long ReadFontStream(FT_Stream stream, unsigned long offset, unsigned char* buffer,
                             unsigned long count) {
    if (count == 0) {
        return offset > stream->size ? 1 : 0;
    }

    if (offset >= stream->size) {
        return 0;
    }

    const unsigned long available = stream->size - offset;
    const unsigned long length = count < available ? count : available;
    const auto* data = static_cast<const FontFaceData*>(stream->descriptor.pointer);
    return data->Read(offset, Span<uint8>(buffer, length)) ? length : 0;
}

} // namespace

Result<FT_Face> OpenFreeTypeFace(FreeTypeLibrary& library, const FontFaceData& data, FT_Long index,
                                 FT_StreamRec& stream) noexcept {
    if (auto began = data.BeginReads(); !began) {
        return Result<FT_Face>::Failure(began.Error());
    }

    FT_Open_Args arguments{};
    if (data.Kind() == FontFaceDataKind::Stream) {
        stream = {};
        stream.size = static_cast<unsigned long>(data.ByteCount());
        // FreeType 구조체가 const를 받지 않는다. 콜백은 읽기만 한다.
        stream.descriptor.pointer = const_cast<FontFaceData*>(&data);
        stream.read = ReadFontStream;
        arguments.flags = FT_OPEN_STREAM;
        arguments.stream = &stream;
    } else {
        auto bytes = data.Load();
        if (!bytes) {
            return Result<FT_Face>::Failure(bytes.Error());
        }

        arguments.flags = FT_OPEN_MEMORY;
        arguments.memory_base = bytes.Value().Data();
        arguments.memory_size = static_cast<FT_Long>(bytes.Value().Size());
    }

    FT_Face face = nullptr;
    const uint64 failedAllocations = library.FailedAllocations();
    const FT_Error error = FT_Open_Face(library.Get(), &arguments, index, &face);
    ErrorCode failure = data.ReadError();
    if (failure == ErrorCode::None && library.FailedAllocations() != failedAllocations) {
        failure = ErrorCode::OutOfMemory;
    }

    if (failure != ErrorCode::None) {
        if (error == FT_Err_Ok) {
            FT_Done_Face(face);
        }

        return Result<FT_Face>::Failure(failure);
    }

    if (error != FT_Err_Ok) {
        Log::Warning(LogTextLayoutStream, "Cannot open font sub-face {Index}: {Error}",
                     static_cast<int64>(index), FreeTypeErrorText(error));
        return Result<FT_Face>::Failure(FreeTypeErrorCode(error, ErrorCode::InvalidArgument));
    }

    return Result<FT_Face>::Success(face);
}

} // namespace rocks::text::detail
