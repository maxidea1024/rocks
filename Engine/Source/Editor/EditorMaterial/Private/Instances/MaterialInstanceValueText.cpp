#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceValueText.h"

#include "MaterialInstanceRow.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView OverrideMark = ".Override=";
constexpr StringView ValueMark = ".Value=\"";
constexpr StringView TrueText = "True";
constexpr StringView FalseText = "False";
constexpr StringView NoAssetText = "None";
constexpr StringView ColorNames[] = {"R", "G", "B", "A"};
constexpr StringView VectorNames[] = {"X", "Y", "Z", "W"};
constexpr StringView FontValueMark = "(FontValue=";
constexpr StringView FontPageMark = ",FontPage=";
constexpr usize ValueTextBytes = 256;

struct Escape {
    char plain;
    char written;
};

// UE FString::ReplaceCharWithEscapedChar의 짝이다.
constexpr Escape Escapes[] = {{'\n', 'n'},  {'\r', 'r'},  {'\t', 't'},
                              {'\'', '\''}, {'\\', '\\'}, {'"', '"'}};

// 글의 항목 하나다. 글을 빌린다.
struct ValueEntry {
    StringView name;
    // 따옴표 안의 글이다(역슬래시가 남아 있다).
    StringView value;
    bool isOverridden = false;
    bool hasValue = false;
    bool isUsed = false;
};

StringView Part(StringView text, usize begin, usize end) noexcept {
    return StringView(text.Data() + begin, end - begin);
}

bool ReadBool(StringView text, bool& out) noexcept {
    const bool isTrue = EqualsIgnoringAsciiCase(text, TrueText) || text == "1";
    out = isTrue;
    return isTrue || EqualsIgnoringAsciiCase(text, FalseText) || text == "0";
}

// text의 항목을 차례로 visit에 넘긴다. visit이 거짓이면 멈춘다.
template <typename Visit>
void VisitEntries(StringView text, Visit&& visit) noexcept {
    usize at = 0;
    ValueEntry entry;
    while (at < text.ByteCount()) {
        const StringView rest = Part(text, at, text.ByteCount());
        const usize mark = rest.Find(OverrideMark, StringComparison::CaseSensitive);
        if (mark == StringView::NotFound) {
            return;
        }

        entry = {};
        entry.name = Part(rest, 0, mark).TrimAscii();
        usize end = mark + OverrideMark.ByteCount();
        const usize flag = end;
        while (end < rest.ByteCount() && rest.Data()[end] != ',') {
            ++end;
        }

        const bool isRead = ReadBool(Part(rest, flag, end).TrimAscii(), entry.isOverridden);
        end = end < rest.ByteCount() ? end + 1 : end;

        // 값은 같은 이름으로 바로 뒤에 온다.
        const StringView next = Part(rest, end, rest.ByteCount());
        const usize value = entry.name.ByteCount() + ValueMark.ByteCount();
        if (entry.isOverridden && next.ByteCount() >= value &&
            Part(next, 0, entry.name.ByteCount()) == entry.name &&
            Part(next, entry.name.ByteCount(), value) == ValueMark) {
            usize quote = value;
            while (quote < next.ByteCount() && next.Data()[quote] != '"') {
                quote += next.Data()[quote] == '\\' ? 2 : 1;
            }

            if (quote < next.ByteCount()) {
                entry.value = Part(next, value, quote);
                entry.hasValue = true;
                end += quote + 1;
                end += end < rest.ByteCount() && rest.Data()[end] == ',' ? 1 : 0;
            }
        }

        at += end;
        if (isRead && !entry.name.IsEmpty() && !visit(entry)) {
            return;
        }
    }
}

// 바꿀 글자 사이는 통째로 붙인다. String은 붙일 때마다 UTF-8을 보므로 한글 같은 글자를 가르면 안
// 된다.
Result<void> AppendEscaped(StringView text, String& out) noexcept {
    usize start = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        for (const Escape& escape : Escapes) {
            if (escape.plain != text.Data()[index]) {
                continue;
            }

            const char bytes[2] = {'\\', escape.written};
            if (auto added = out.TryAppend(Part(text, start, index)); !added) {
                return added;
            }

            if (auto added = out.TryAppend(StringView(bytes, 2)); !added) {
                return added;
            }

            start = index + 1;
            break;
        }
    }

    return out.TryAppend(Part(text, start, text.ByteCount()));
}

Result<void> AppendUnescaped(StringView text, String& out) noexcept {
    usize start = 0;
    for (usize index = 0; index + 1 < text.ByteCount(); ++index) {
        if (text.Data()[index] != '\\') {
            continue;
        }

        if (auto added = out.TryAppend(Part(text, start, index)); !added) {
            return added;
        }

        // 모르는 글자는 역슬래시만 뺀다.
        ++index;
        start = index;
        for (const Escape& escape : Escapes) {
            if (escape.written != text.Data()[index]) {
                continue;
            }

            if (auto added = out.TryAppend(StringView(&escape.plain, 1)); !added) {
                return added;
            }

            start = index + 1;
            break;
        }
    }

    return out.TryAppend(Part(text, start, text.ByteCount()));
}

// "(R=1,G=0,…)"를 네 성분으로 나눈다. 성분은 준 순서로 모두 있어야 한다.
bool SplitComponents(StringView text, const StringView (&names)[4], StringView (&out)[4]) noexcept {
    text = text.TrimAscii();
    if (text.ByteCount() < 2 || text.Data()[0] != '(' || text.Data()[text.ByteCount() - 1] != ')') {
        return false;
    }

    usize at = 1;
    const usize last = text.ByteCount() - 1;
    for (usize index = 0; index < 4; ++index) {
        usize end = at;
        while (end < last && text.Data()[end] != ',') {
            ++end;
        }

        StringView name;
        StringView value;
        if (!Part(text, at, end).Split("=", name, value) ||
            !EqualsIgnoringAsciiCase(name.TrimAscii(), names[index])) {
            return false;
        }

        out[index] = value.TrimAscii();
        const bool isLast = index == 3;
        if (isLast != (end == last)) {
            return false;
        }

        at = end + 1;
    }

    return true;
}

bool ReadNumbers(StringView text, double (&out)[material::MaterialParameterComponents]) noexcept {
    StringView parts[4];
    if (!SplitComponents(text, ColorNames, parts) && !SplitComponents(text, VectorNames, parts)) {
        return false;
    }

    double read[4] = {};
    for (usize index = 0; index < 4; ++index) {
        const Result<double> number = TryParseDouble(parts[index]);
        if (!number || !math::IsFinite(number.Value())) {
            return false;
        }

        read[index] = number.Value();
    }

    for (usize index = 0; index < 4; ++index) {
        out[index] = read[index];
    }

    return true;
}

bool ReadFlags(StringView text, double (&out)[material::MaterialParameterComponents]) noexcept {
    StringView parts[4];
    bool flags[4] = {};
    if (!SplitComponents(text, ColorNames, parts)) {
        return false;
    }

    for (usize index = 0; index < 4; ++index) {
        if (!ReadBool(parts[index], flags[index])) {
            return false;
        }
    }

    for (usize index = 0; index < 4; ++index) {
        out[index] = flags[index] ? 1.0 : 0.0;
    }

    return true;
}

bool ReadAsset(StringView text, MaterialInstanceCell cell, const MaterialInstanceAssetText& assets,
               AssetId& out) noexcept {
    out = {};
    if (text.IsEmpty() || EqualsIgnoringAsciiCase(text, NoAssetText)) {
        return true;
    }

    if (!assets.read.IsBound()) {
        return false;
    }

    const Result<AssetId> asset = assets.read.Execute(text, cell);
    out = asset ? asset.Value() : AssetId{};
    return asset.IsOk();
}

// 글꼴 칸의 값이다. 에셋의 글에 쉼표와 괄호가 있을 수 있어 페이지는 뒤에서 찾는다.
bool ReadFont(StringView text, const MaterialInstanceAssetText& assets,
              MaterialParameterValue& out) noexcept {
    const usize mark =
        text.Find(FontPageMark, StringComparison::IgnoreAsciiCase, StringSearchDirection::FromEnd);
    if (!text.StartsWith(FontValueMark) || !text.EndsWith(")") || mark == StringView::NotFound ||
        mark < FontValueMark.ByteCount()) {
        return false;
    }

    const Result<int32> page = TryParseInt32(
        Part(text, mark + FontPageMark.ByteCount(), text.ByteCount() - 1).TrimAscii());
    AssetId font;
    if (!page || !ReadAsset(Part(text, FontValueMark.ByteCount(), mark).TrimAscii(),
                            MaterialInstanceCell::Font, assets, font)) {
        return false;
    }

    out.asset = font.value;
    out.fontPage = page.Value();
    return true;
}

// 커브 칸의 값이다. 커브의 참조 글이나 행 번호다(UE는 행 번호를 적는다).
bool ReadCurve(const MaterialInstanceRow& row, StringView text,
               const MaterialInstanceAssetText& assets, double& out) noexcept {
    if (const Result<double> number = TryParseDouble(text)) {
        const bool isRow = number.Value() >= 0.0 &&
                           number.Value() < static_cast<double>(row.curves.Size()) &&
                           math::Floor(number.Value()) == number.Value();
        out = isRow ? number.Value() : out;
        return isRow;
    }

    AssetId curve;
    if (!ReadAsset(text, row.cell, assets, curve) || curve.IsNull()) {
        return false;
    }

    for (usize index = 0; index < row.curves.Size(); ++index) {
        if (row.curves[index] == curve) {
            out = static_cast<double>(index);
            return true;
        }
    }

    return false;
}

bool ReadValue(const MaterialInstanceRow& row, StringView text,
               const MaterialInstanceAssetText& assets, MaterialParameterValue& out) noexcept {
    text = text.TrimAscii();
    switch (row.cell) {
    case MaterialInstanceCell::Scalar: {
        const Result<float> number = TryParseFloat(text);
        if (!number || !math::IsFinite(number.Value())) {
            return false;
        }

        out.numbers[0] = number.Value();
        return true;
    }
    case MaterialInstanceCell::Number: {
        const Result<int32> number = TryParseInt32(text);
        out.numbers[0] = number ? number.Value() : out.numbers[0];
        return number.IsOk();
    }
    case MaterialInstanceCell::Curve:
        return ReadCurve(row, text, assets, out.numbers[0]);
    case MaterialInstanceCell::Color:
    case MaterialInstanceCell::Channel:
        if (!ReadNumbers(text, out.numbers)) {
            return false;
        }

        // 저장은 float다. 담지 못하는 값은 거절하고, 화면과 견줄 때 같은 값이게 맞춘다.
        for (double& number : out.numbers) {
            if (math::Abs(number) > static_cast<double>(NumericLimits<float>::Max())) {
                return false;
            }

            number = static_cast<double>(static_cast<float>(number));
        }

        return true;
    case MaterialInstanceCell::Vector:
        return ReadNumbers(text, out.numbers);
    case MaterialInstanceCell::Toggle: {
        bool isOn = false;
        if (!ReadBool(text, isOn)) {
            return false;
        }

        out.numbers[0] = isOn ? 1.0 : 0.0;
        return true;
    }
    case MaterialInstanceCell::Mask:
        return ReadFlags(text, out.numbers);
    case MaterialInstanceCell::Texture:
    case MaterialInstanceCell::SparseVolumeTexture:
    case MaterialInstanceCell::VirtualTexture: {
        AssetId asset;
        if (!ReadAsset(text, row.cell, assets, asset)) {
            return false;
        }

        out.asset = asset.value;
        return true;
    }
    case MaterialInstanceCell::Font:
        return ReadFont(text, assets, out);
    case MaterialInstanceCell::None:
    case MaterialInstanceCell::SceneTexture:
        break;
    }

    return false;
}

Result<void> AppendAsset(AssetId asset, const MaterialInstanceAssetText& assets,
                         String& out) noexcept {
    if (asset.IsNull()) {
        return out.TryAppend(NoAssetText);
    }

    return assets.write.IsBound() ? assets.write.Execute(asset, out)
                                  : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AppendValue(const MaterialInstanceRow& row, const MaterialInstanceAssetText& assets,
                         String& out) noexcept {
    const double (&numbers)[material::MaterialParameterComponents] = row.own.value.numbers;
    StringBuilder<ValueTextBytes> text(out.GetAllocator());
    Result<void> built = Result<void>::Success();
    switch (row.cell) {
    case MaterialInstanceCell::Scalar:
        built = text.TryAppendFormat("{}", static_cast<float>(numbers[0]));
        break;
    case MaterialInstanceCell::Number:
        built = text.TryAppendFormat("{}", static_cast<int32>(numbers[0]));
        break;
    case MaterialInstanceCell::Curve: {
        // 번호가 아니라 커브를 적는다. atlas가 달라도 같은 커브를 찾는다.
        const bool isRow = numbers[0] >= 0.0 && numbers[0] < static_cast<double>(row.curves.Size());
        if (isRow && !row.curves[static_cast<usize>(numbers[0])].IsNull()) {
            return AppendAsset(row.curves[static_cast<usize>(numbers[0])], assets, out);
        }

        built = text.TryAppendFormat("{}", static_cast<float>(numbers[0]));
        break;
    }
    case MaterialInstanceCell::Color:
    case MaterialInstanceCell::Channel:
        built = text.TryAppendFormat("(R={},G={},B={},A={})", static_cast<float>(numbers[0]),
                                     static_cast<float>(numbers[1]), static_cast<float>(numbers[2]),
                                     static_cast<float>(numbers[3]));
        break;
    case MaterialInstanceCell::Vector:
        built = text.TryAppendFormat("(X={},Y={},Z={},W={})", numbers[0], numbers[1], numbers[2],
                                     numbers[3]);
        break;
    case MaterialInstanceCell::Toggle:
        return out.TryAppend(numbers[0] != 0.0 ? TrueText : FalseText);
    case MaterialInstanceCell::Mask: {
        const auto flag = [&numbers](usize index) noexcept {
            return numbers[index] != 0.0 ? TrueText : FalseText;
        };
        built = text.TryAppendFormat("(R={},G={},B={},A={})", flag(0), flag(1), flag(2), flag(3));
        break;
    }
    case MaterialInstanceCell::Texture:
    case MaterialInstanceCell::SparseVolumeTexture:
    case MaterialInstanceCell::VirtualTexture:
        return AppendAsset(AssetId{row.own.value.asset}, assets, out);
    case MaterialInstanceCell::Font: {
        Result<void> written = out.TryAppend(FontValueMark);
        written = written ? AppendAsset(AssetId{row.own.value.asset}, assets, out) : Move(written);
        built = written ? text.TryAppendFormat("{}{})", FontPageMark, row.own.value.fontPage)
                        : Move(written);
        break;
    }
    case MaterialInstanceCell::None:
    case MaterialInstanceCell::SceneTexture:
        break;
    }

    return built ? out.TryAppend(text.View()) : Move(built);
}

Result<void> AppendAll(Span<const StringView> parts, String& out) noexcept {
    for (const StringView part : parts) {
        if (auto added = out.TryAppend(part); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool HasValueText(Span<const MaterialInstanceRow> rows, usize index) noexcept {
    return index < rows.Size() && rows[index].kind == MaterialInstanceRowKind::Parameter &&
           rows[index].cell != MaterialInstanceCell::None &&
           !rows[index].parameter.name.View().IsEmpty();
}

} // namespace

Result<usize> WriteMaterialInstanceValues(Span<const MaterialInstanceRow> rows,
                                          Span<const usize> chosen,
                                          const MaterialInstanceAssetText& assets,
                                          String& out) noexcept {
    bool isFirst = true;
    usize unwritten = 0;
    String value(out.GetAllocator());
    for (const usize index : chosen) {
        if (!HasValueText(rows, index)) {
            continue;
        }

        const MaterialInstanceRow& row = rows[index];
        const StringView name = row.parameter.name.View();
        Result<void> written = Result<void>::Success();
        if (row.own.isOverridden) {
            value.Clear();
            written = AppendValue(row, assets, value);
            if (!written && written.Error() != ErrorCode::OutOfMemory) {
                // 지운 에셋은 적을 글이 없다. None으로 적으면 붙인 곳의 값을 지운다.
                ++unwritten;
                continue;
            }
        }

        written = written && !isFirst ? out.TryAppend(",") : Move(written);
        isFirst = false;
        const StringView head[] = {name, OverrideMark, row.own.isOverridden ? TrueText : FalseText};
        written = written ? AppendAll(head, out) : Move(written);

        if (written && row.own.isOverridden) {
            const StringView tail[] = {",", name, ValueMark};
            written = AppendAll(tail, out);
            written = written ? AppendEscaped(value.View(), out) : Move(written);
            written = written ? out.TryAppend("\"") : Move(written);
        }

        if (!written) {
            return Result<usize>::Failure(written.Error());
        }
    }

    return Result<usize>::Success(unwritten);
}

bool HasMaterialInstanceValues(StringView text) noexcept {
    bool isFound = false;
    VisitEntries(text, [&isFound](const ValueEntry&) noexcept {
        isFound = true;
        return false;
    });
    return isFound;
}

Result<void> ReadMaterialInstanceValues(Span<const MaterialInstanceRow> rows,
                                        Span<const usize> chosen, StringView text,
                                        const MaterialInstanceAssetText& assets,
                                        MaterialInstanceValueEdits& out) noexcept {
    Allocator& allocator = out.edits.GetAllocator();
    Array<ValueEntry> entries(allocator);
    Result<void> kept = Result<void>::Success();
    VisitEntries(text, [&entries, &kept](const ValueEntry& entry) noexcept {
        kept = entries.TryPushBack(entry);
        return kept.IsOk();
    });
    if (!kept) {
        return kept;
    }

    String value(allocator);
    for (const usize index : chosen) {
        if (!HasValueText(rows, index)) {
            continue;
        }

        const MaterialInstanceRow& row = rows[index];
        ValueEntry* found = nullptr;
        for (ValueEntry& entry : entries) {
            if (!entry.isUsed &&
                EqualsIgnoringAsciiCase(entry.name, row.parameter.name.View().TrimAscii())) {
                found = &entry;
                break;
            }
        }

        if (found == nullptr) {
            continue;
        }

        found->isUsed = true;
        MaterialInstanceRowEdit edit;
        edit.row = index;
        edit.value = row.own;
        edit.value.isOverridden = found->isOverridden;
        if (found->isOverridden) {
            value.Clear();
            if (auto plain = AppendUnescaped(found->value, value); !plain) {
                return plain;
            }

            if (!found->hasValue || !ReadValue(row, value.View(), assets, edit.value.value)) {
                ++out.unreadable;
                continue;
            }
        } else {
            edit.value.value = row.inherited;
        }

        if (auto added = out.edits.TryPushBack(edit); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
