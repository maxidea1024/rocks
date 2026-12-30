#pragma once

#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Core/Move.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiWindowHost/Text/FontText.h>

// 저장소 시험 글꼴로 FontText를 준비하는 도우미다(Docs/Design/Font 13.8절 A).
namespace rocks::ui::fonttexttest {

inline constexpr const char* RobotoPath =
    "Engine/Source/ThirdParty/TestFontRoboto/"
    "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";

// Roboto로 Regular와 Bold를 둔 글꼴을 준비한다. 두 typeface는 자료가 따로라 face도 둘이다.
inline bool InitializeRoboto(Allocator& allocator, FontText& font,
                             const text::GlyphCacheSettings& settings = {}) noexcept {
    if (!textlayouttest::EnsureTextLibraries()) {
        return false;
    }

    auto backend = text::CreateTextBackend({.allocator = &allocator});
    Array<uint8> bytes(allocator);
    if (!backend || !textlayouttest::ReadTestFile(RobotoPath, bytes)) {
        return false;
    }

    auto regular = text::FontFaceData::TryCreate(allocator, bytes.View());
    auto bold = text::FontFaceData::TryCreate(allocator, bytes.View());
    if (!regular || !bold) {
        return false;
    }

    const text::CompositeTypefaceEntry entries[] = {
        {.name = "Regular", .face = {.data = Move(regular.Value())}},
        {.name = "Bold", .face = {.data = Move(bold.Value())}}};
    return font.Initialize(Move(backend.Value()), {.defaultTypeface = entries}, settings).IsOk();
}

} // namespace rocks::ui::fonttexttest
