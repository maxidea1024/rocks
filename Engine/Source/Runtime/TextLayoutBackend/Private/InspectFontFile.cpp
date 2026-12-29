#include "FreeTypeErrors.h"
#include "FreeTypeFaceInfo.h"
#include "FreeTypeLibrary.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <TextLayoutBackend/InspectFontFile.h>

namespace rocks::text {

namespace {

inline constexpr LogCategory LogFontInspection{"TextLayoutBackend"};

// 연 face가 글자를 그릴 수 있는지다. 못 그리는 까닭을, 그릴 수 있으면 null을 돌려준다. FreeType은
// 열 때 유니코드 문자 맵만 고르고, 없으면 비워 둔다.
const char* FindFaceProblem(FT_Face face) noexcept {
    if (face->charmap == nullptr) {
        return "it has no Unicode character map";
    }

    return FT_IS_SCALABLE(face) != 0 && face->units_per_EM == 0 ? "its units per em is zero"
                                                                : nullptr;
}

} // namespace

Result<void> InspectFontFile(Allocator& allocator, Span<const uint8> bytes,
                             Array<FontFaceInfo>& out) noexcept {
    out.Clear();
    if (bytes.Size() > static_cast<usize>(NumericLimits<int32>::Max())) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    detail::FreeTypeLibrary library(allocator);
    if (auto created = library.Create(); !created) {
        return created;
    }

    FT_Open_Args arguments{};
    arguments.flags = FT_OPEN_MEMORY;
    arguments.memory_base = bytes.Data();
    arguments.memory_size = static_cast<FT_Long>(bytes.Size());
    // 하위 face 수는 첫 face를 열면 안다.
    FT_Long faceCount = 1;
    for (FT_Long index = 0; index < faceCount; ++index) {
        FT_Face face = nullptr;
        const FT_Error error = FT_Open_Face(library.Get(), &arguments, index, &face);
        if (library.AllocationFailed()) {
            if (error == FT_Err_Ok) {
                FT_Done_Face(face);
            }

            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const char* problem =
            error != FT_Err_Ok ? detail::FreeTypeErrorText(error) : FindFaceProblem(face);
        if (problem != nullptr) {
            if (error == FT_Err_Ok) {
                FT_Done_Face(face);
            }

            Log::Warning(LogFontInspection, "Font sub-face {Index} cannot be used: {Reason}",
                         static_cast<int64>(index), problem);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        faceCount = face->num_faces;
        auto info = out.TryEmplaceBack(allocator);
        auto read = info ? detail::ReadFreeTypeFaceInfo(face, *info.Value())
                         : Result<void>::Failure(info.Error());
        FT_Done_Face(face);
        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::text
