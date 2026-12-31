#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Font/FontIssue.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Font;
class ObjectRegistry;
class Texture2D;
struct CompositeFontDesc;
struct FontPageInfo;
struct PrebakedFontData;
struct TypefaceDesc;

// Font 하나를 훑어 잘못을 모은다(ValidateFont의 본체). 잘못이 있어도 끝까지 본다. 함수의 오류는
// 할당 실패처럼 검사를 그만두어야 하는 것뿐이다.
class FontChecker {
public:
    FontChecker(ObjectRegistry& registry, const ObjectAccessContext& access,
                Array<FontIssue>& issues) noexcept
        : registry_(registry), access_(access), issues_(issues) {
    }

    Result<void> Check(const Font& font) noexcept;

private:
    using Kind = FontIssue::Kind;
    using Part = FontIssue::Part;

    // 지금 보는 부분의 잘못이다.
    Result<void> Add(Kind kind, usize item = 0) noexcept;
    // condition이 참이면 더한다.
    Result<void> AddIf(bool condition, Kind kind, usize item = 0) noexcept;

    Result<void> CheckComposite(const CompositeFontDesc& composite) noexcept;
    Result<void> CheckSubTypeface(ObjectHandle subTypeface) noexcept;
    Result<void> CheckEntries(const TypefaceDesc& typeface) noexcept;
    Result<void> CheckFace(ObjectHandle face, int32 subFaceIndex, usize item) noexcept;
    Result<void> CheckScaling(float scaling) noexcept;
    Result<void> CheckPrebaked(const PrebakedFontData& prebaked) noexcept;
    Result<void> CheckPages(const PrebakedFontData& prebaked) noexcept;
    // hasPageSizes면 칸이 페이지 안인지도 본다.
    Result<void> CheckCharacters(const PrebakedFontData& prebaked, bool hasPageSizes) noexcept;
    Result<void> CheckPageSource(const Texture2D& page, const FontPageInfo& info,
                                 usize item) noexcept;

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    Array<FontIssue>& issues_;
    Part part_ = Part::Font;
    uint32 subTypeface_ = 0;
};

} // namespace rocks
