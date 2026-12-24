#pragma once

#include <Meta/Annotations.h>
#include <UiCore/Styles/Typeface.h>

namespace rocks::ui {

// 저장하는 글꼴 typeface다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.2절
// 2항 — 리플렉션 enum, 저장은 enumerator 이름). 뜻은 UiCore Typeface와 같다(UiCore는 리플렉션
// 모듈이 아니라 저장용 enum을 따로 둔다).
ROCKS_ENUM(ScriptType)
enum class WidgetTypeface : uint8 {
    Regular,
    Medium,
    Light,
    VeryLight,
    Bold,
    Black,
    Italic,
    BoldItalic,
    BlackItalic,
    BoldCondensed,
    BoldCondensedItalic,
    Mono
};

// 같은 이름의 Typeface다.
constexpr Typeface ToTypeface(WidgetTypeface typeface) noexcept {
    return static_cast<Typeface>(typeface);
}

static_assert(ToTypeface(WidgetTypeface::Bold) == Typeface::Bold &&
                  ToTypeface(WidgetTypeface::BoldCondensed) == Typeface::BoldCondensed &&
                  ToTypeface(WidgetTypeface::Mono) == Typeface::Mono,
              "WidgetTypeface must follow Typeface");

} // namespace rocks::ui
