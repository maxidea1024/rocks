#include "FontEntryNames.h"

#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

// 겹치는 이름에 붙이는 첫 번호다.
constexpr uint32 FirstRepeatNumber = 2;

// 글이 Name으로 없는 이름(빈 글·"None")이면 기본 이름이다.
StringView OrDefault(StringView text) noexcept {
    return NameTextEquals(text, StringView()) ? DefaultFontEntryName : text;
}

bool IsUsed(Span<const String> names, StringView name) noexcept {
    for (const String& used : names) {
        if (NameTextEquals(used.View(), name)) {
            return true;
        }
    }

    return false;
}

bool HasRepeat(Span<const String> names) noexcept {
    for (usize index = 1; index < names.Size(); ++index) {
        if (IsUsed(names.Slice(0, index), names[index].View())) {
            return true;
        }
    }

    return false;
}

Result<void> AssignFullName(const text::FontFaceInfo& face, String& out) noexcept {
    const StringView family = face.family.View();
    const StringView style = face.style.View();
    auto assigned = out.TryAssign(OrDefault(family.IsEmpty() ? style : family));
    if (!assigned || family.IsEmpty() || style.IsEmpty()) {
        return assigned;
    }

    if (auto spaced = out.TryAppend(" "); !spaced) {
        return spaced;
    }

    return out.TryAppend(style);
}

} // namespace

Result<void> MakeFontEntryNames(Span<const text::FontFaceInfo> faces, Array<String>& out) noexcept {
    out.Clear();
    for (const text::FontFaceInfo& face : faces) {
        auto name = out.TryEmplaceBack(out.GetAllocator());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto assigned = name.Value()->TryAssign(OrDefault(face.style.View())); !assigned) {
            return assigned;
        }
    }

    if (!HasRepeat(out.View())) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < faces.Size(); ++index) {
        if (auto assigned = AssignFullName(faces[index], out[index]); !assigned) {
            return assigned;
        }
    }

    // 앞의 이름들과만 견준다. 뒤의 이름은 자기 차례에 번호를 받는다.
    for (usize index = 1; index < out.Size(); ++index) {
        const Span<const String> earlier = out.View().Slice(0, index);
        if (!IsUsed(earlier, out[index].View())) {
            continue;
        }

        // 앞의 이름이 index개라 그만큼 안에서 빈 번호가 나온다.
        for (uint32 number = FirstRepeatNumber;; ++number) {
            auto numbered = TryFormat(out.GetAllocator(), "{} {}", out[index].View(), number);
            if (!numbered) {
                return Result<void>::Failure(numbered.Error());
            }

            if (!IsUsed(earlier, numbered.Value().View())) {
                out[index] = Move(numbered.Value());
                break;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
