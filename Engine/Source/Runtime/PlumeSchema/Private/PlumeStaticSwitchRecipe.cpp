#include <PlumeSchema/PlumeStaticSwitchRecipe.h>

#include <Core/Move.h>

// static bool 머티리얼 레시피 값이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절).
namespace rocks {

namespace {

constexpr char StaticSwitchListSeparator = ';';
constexpr char StaticSwitchValueSeparator = '=';
constexpr char StaticSwitchInputSeparator = '|';

bool IsCanonicalStaticSwitches(Span<const PlumeStaticSwitchValue> values) noexcept {
    if (values.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        if (!PlumeStaticSwitchNameValid(values[index].name.View())) {
            return false;
        }

        if (index > 0 && StringView::CompareBytes(values[index - 1].name.View(),
                                                  values[index].name.View()) >= 0) {
            return false;
        }

        // 머티리얼 매개변수 이름은 대소문자를 가리지 않으므로(UE FName) 접어서 같은 이름도 없다.
        for (usize other = 0; other < index; ++other) {
            if (CompareIgnoringAsciiCase(values[other].name.View(), values[index].name.View()) ==
                0) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

bool PlumeStaticSwitchNameValid(StringView name) noexcept {
    if (name.IsEmpty() || !name.IsValidUtf8()) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const auto byte = static_cast<unsigned char>(name.Data()[index]);
        if (byte < 0x20 || byte == 0x7F ||
            byte == static_cast<unsigned char>(StaticSwitchListSeparator) ||
            byte == static_cast<unsigned char>(StaticSwitchValueSeparator) ||
            byte == static_cast<unsigned char>(StaticSwitchInputSeparator)) {
            return false;
        }
    }

    return true;
}

Result<void> PlumeCanonicalizeStaticSwitches(Array<PlumeStaticSwitchValue>& values) noexcept {
    for (const PlumeStaticSwitchValue& value : values) {
        if (!PlumeStaticSwitchNameValid(value.name.View())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 뒤에서부터 처음 보는 이름만 남긴다(나중 binding이 이긴다).
    Array<PlumeStaticSwitchValue> kept(values.GetAllocator());
    if (auto reserved = kept.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    for (usize index = values.Size(); index > 0; --index) {
        PlumeStaticSwitchValue& value = values[index - 1];
        bool seen = false;
        for (const PlumeStaticSwitchValue& known : kept) {
            seen = seen || CompareIgnoringAsciiCase(known.name.View(), value.name.View()) == 0;
        }

        if (!seen) {
            (void)kept.TryPushBack(Move(value));
        }
    }

    kept.Sort([](const PlumeStaticSwitchValue& left, const PlumeStaticSwitchValue& right) noexcept {
        return StringView::CompareBytes(left.name.View(), right.name.View()) < 0;
    });
    values = Move(kept);
    return Result<void>::Success();
}

Result<void> EncodePlumeStaticSwitchRecipe(StringView vertexInput,
                                           Span<const PlumeStaticSwitchValue> canonical,
                                           String& out) noexcept {
    out.Clear();
    if (!PlumeStaticSwitchNameValid(vertexInput) || !IsCanonicalStaticSwitches(canonical)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const char input[] = {StaticSwitchInputSeparator};
    const char list[] = {StaticSwitchListSeparator};
    const char assign[] = {StaticSwitchValueSeparator};
    if (auto appended = out.TryAppend(vertexInput); !appended) {
        return appended;
    }

    if (auto appended = out.TryAppend(StringView(input, 1)); !appended) {
        return appended;
    }

    for (usize index = 0; index < canonical.Size(); ++index) {
        if (index > 0) {
            if (auto appended = out.TryAppend(StringView(list, 1)); !appended) {
                return appended;
            }
        }

        if (auto appended = out.TryAppend(canonical[index].name.View()); !appended) {
            return appended;
        }

        if (auto appended = out.TryAppend(StringView(assign, 1)); !appended) {
            return appended;
        }

        if (auto appended =
                out.TryAppend(canonical[index].value ? StringView("1") : StringView("0"));
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> DecodePlumeStaticSwitchRecipe(StringView text, StringView& vertexInput,
                                           Array<PlumeStaticSwitchValue>& out) noexcept {
    out.Clear();
    vertexInput = StringView();
    usize at = 0;
    while (at < text.ByteCount() && text.Data()[at] != StaticSwitchInputSeparator) {
        ++at;
    }

    if (at == text.ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView input = text.SliceBytes(0, at);
    if (!PlumeStaticSwitchNameValid(input)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize begin = at + 1;
    while (begin <= text.ByteCount()) {
        usize end = begin;
        while (end < text.ByteCount() && text.Data()[end] != StaticSwitchListSeparator) {
            ++end;
        }

        // 원소는 `<이름>=<0|1>`이다(값은 한 글자라 마지막 '='를 본다).
        const StringView element = text.SliceBytes(begin, end - begin);
        if (element.ByteCount() < 3 ||
            element.Data()[element.ByteCount() - 2] != StaticSwitchValueSeparator) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const char digit = element.Data()[element.ByteCount() - 1];
        if (digit != '0' && digit != '1') {
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        PlumeStaticSwitchValue value(out.GetAllocator());
        if (auto assigned = value.name.TryAssign(element.SliceBytes(0, element.ByteCount() - 2));
            !assigned) {
            out.Clear();
            return assigned;
        }

        value.value = digit == '1';
        if (auto pushed = out.TryPushBack(Move(value)); !pushed) {
            out.Clear();
            return pushed;
        }

        if (end == text.ByteCount()) {
            break;
        }

        begin = end + 1;
    }

    if (!IsCanonicalStaticSwitches(out.View())) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    vertexInput = input;
    return Result<void>::Success();
}

} // namespace rocks
