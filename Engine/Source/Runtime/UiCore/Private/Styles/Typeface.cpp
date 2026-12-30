#include "TypefaceNameTable.h"

#include <Base/PlacementNew.h>
#include <Core/Memory/SystemAllocator.h>
#include <UiCore/Styles/Typeface.h>

namespace rocks::ui {

namespace {

detail::TypefaceNameTable& ProcessTypefaceNames() noexcept {
    // 소멸하지 않는 정적 저장소다. 프로세스가 끝날 때 스타일을 쓰는 다른 정적 객체보다 먼저
    // 사라지지 않는다.
    alignas(SystemAllocator) static unsigned char allocatorStorage[sizeof(SystemAllocator)];
    alignas(detail::TypefaceNameTable) static unsigned char
        tableStorage[sizeof(detail::TypefaceNameTable)];
    static SystemAllocator* const allocator =
        ::new (static_cast<void*>(allocatorStorage)) SystemAllocator();
    static detail::TypefaceNameTable* const table =
        ::new (static_cast<void*>(tableStorage)) detail::TypefaceNameTable(*allocator);
    return *table;
}

} // namespace

StringView TypefaceName(Typeface typeface) noexcept {
    switch (typeface) {
    case Typeface::Medium:
        return "Medium";
    case Typeface::Light:
        return "Light";
    case Typeface::VeryLight:
        return "VeryLight";
    case Typeface::Bold:
        return "Bold";
    case Typeface::Black:
        return "Black";
    case Typeface::Italic:
        return "Italic";
    case Typeface::BoldItalic:
        return "BoldItalic";
    case Typeface::BlackItalic:
        return "BlackItalic";
    case Typeface::BoldCondensed:
        return "BoldCondensed";
    case Typeface::BoldCondensedItalic:
        return "BoldCondensedItalic";
    case Typeface::Mono:
        return "Mono";
    case Typeface::First:
        return StringView();
    case Typeface::Regular:
        return "Regular";
    }

    bool found = false;
    const StringView name = ProcessTypefaceNames().Find(typeface, found);
    return found ? name : StringView("Regular");
}

Result<Typeface> FindOrAddTypeface(StringView name) noexcept {
    return ProcessTypefaceNames().FindOrAdd(name);
}

} // namespace rocks::ui
