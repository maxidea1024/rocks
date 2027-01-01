#pragma once

// 글꼴 임포트 시험이 함께 쓰는 저장소의 글꼴 파일이다(Docs/Design/Font 14.4절).
namespace rocks::font_import_test {

#define ROCKS_GENERATED_FONTS "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/"

inline constexpr const char* OpenTypePath = ROCKS_GENERATED_FONTS "Roboto-Ascii.otf";
inline constexpr const char* CollectionPath = ROCKS_GENERATED_FONTS "Roboto-NotoNaskhArabic.ttc";
inline constexpr const char* EmojiPath = ROCKS_GENERATED_FONTS "NotoColorEmoji-U1F600.ttf";
inline constexpr const char* WoffPath = ROCKS_GENERATED_FONTS "Roboto-Regular.woff";
inline constexpr const char* RobotoPath =
    "Engine/Source/ThirdParty/TestFontRoboto/"
    "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";

#undef ROCKS_GENERATED_FONTS

} // namespace rocks::font_import_test
