#include "FreeTypeErrors.h"
#include "FreeTypeFaceInfo.h"
#include "FreeTypeLibrary.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <TextLayoutBackend/InspectFontFile.h>

#include <freetype/tttables.h>
#include <freetype/tttags.h>

namespace rocks::text {

namespace {

inline constexpr LogCategory LogFontInspection{"TextLayoutBackend"};

// face에 두 테이블 가운데 하나가 있는지다.
bool HasEitherTable(FT_Face face, FT_ULong tag, FT_ULong other) noexcept {
    for (const FT_ULong wanted : {tag, other}) {
        FT_ULong size = 0;
        if (FT_Load_Sfnt_Table(face, wanted, 0, nullptr, &size) == FT_Err_Ok && size != 0) {
            return true;
        }
    }

    return false;
}

// 연 face가 글자를 그릴 수 있는지다. 못 그리는 까닭을, 그릴 수 있으면 null을 돌려준다. FreeType은
// 열 때 유니코드 문자 맵만 고르고, 없으면 비워 둔다. 꼭 있어야 하는 테이블이 없는 것도 형식에 따라
// 조용히 넘어간다. 그런 글꼴은 글자나 줄 높이가 비어 나온다. 둘째 태그는 비트맵 글꼴의 머리(bhed)와
// 글리프가 65535개를 넘는 글꼴의 확장이다.
const char* FindFaceProblem(FT_Face face) noexcept {
    if (!HasEitherTable(face, TTAG_head, TTAG_bhed)) {
        return "it has no 'head' table";
    }

    if (!HasEitherTable(face, TTAG_hhea, TTAG_HHEA)) {
        return "it has no 'hhea' table";
    }

    if (!HasEitherTable(face, TTAG_maxp, TTAG_MAXP)) {
        return "it has no 'maxp' table";
    }

    if (face->num_glyphs <= 0) {
        return "it has no glyphs";
    }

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
        if (library.FailedAllocations() != 0) {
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
