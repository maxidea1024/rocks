#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorThemeStore.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogColorThemes{"UiFramework.ColorThemes"};
constexpr uint32 DecimalBase = 10;
// uint32 10진 자릿수 상한(10자리)과 " N" 꼬리 칸(공백 + 자릿수)이다.
constexpr usize MaxDecimalDigits = 10;
constexpr usize NumberSuffixCapacity = MaxDecimalDigits + 1;
// 손상 원인(영어 — 로그 문구)이다.
constexpr StringView CauseVersion = "missing or unsupported version";
constexpr StringView CauseShape = "themes or recents is not an array";
constexpr StringView CauseThemeName = "a theme has a missing, empty or too long name";
constexpr StringView CauseThemeColors = "a theme has no colors array";
constexpr StringView CauseDuplicateName = "two themes have the same name";
constexpr StringView CauseColor = "a color is not an object with numeric h, s, v and a";
constexpr StringView CauseLabel = "a color label is not a string";
constexpr StringView CauseMemory = "out of memory while reading";

// 뒤에 reserve자(ASCII)를 붙여도 한도 안이 되게 앞에서부터 자른 이름이다.
Result<StringView> FitThemeName(StringView name, usize reserve) noexcept {
    auto points = name.TryCountCodePoints();
    if (!points) {
        return Result<StringView>::Failure(points.Error());
    }

    if (points.Value() + reserve <= MaxThemeNameLength) {
        return Result<StringView>::Success(name);
    }

    return name.TryLeftCodePoints(MaxThemeNameLength > reserve ? MaxThemeNameLength - reserve : 0);
}

// 이름 뒤에 " N"(0이면 없음)을 붙인다. 합이 한도(128자)를 넘으면 바탕 이름 끝을 잘라 맞춘다(25.7절
// — 번호·" Copy"가 붙은 이름이 저장 파일 읽기에서 거부되지 않게, Rocks 보강).
Result<void> AppendNumbered(String& out, StringView base, uint32 number) noexcept {
    char suffix[NumberSuffixCapacity] = {' '};
    usize suffixLength = 0;
    if (number != 0) {
        char digits[MaxDecimalDigits] = {};
        usize count = 0;
        do {
            digits[count++] = static_cast<char>('0' + number % DecimalBase);
            number /= DecimalBase;
        } while (number > 0 && count < sizeof(digits));
        for (usize i = 0; i < count; ++i) {
            suffix[i + 1] = digits[count - 1 - i];
        }

        suffixLength = count + 1;
    }

    auto fitted = FitThemeName(base, suffixLength);
    if (!fitted) {
        return Result<void>::Failure(fitted.Error());
    }

    auto assigned = out.TryAssign(fitted.Value());
    if (!assigned || suffixLength == 0) {
        return assigned;
    }

    return out.TryAppend(StringView(suffix, suffixLength));
}

bool ContainsNearly(Span<const LinearColor> colors, LinearColor color) noexcept {
    for (const LinearColor& existing : colors) {
        if (AreColorsNearlyEqual(existing, color)) {
            return true;
        }
    }

    return false;
}

// JSON 객체의 h·s·v·a 숫자다. 하나라도 없거나 숫자가 아니면 거짓이다.
bool ReadHsv(JsonValue object, LinearColor& out) noexcept {
    if (!object.IsObject()) {
        return false;
    }

    const char* const keys[] = {"h", "s", "v", "a"};
    float values[4] = {};
    for (usize i = 0; i < 4; ++i) {
        const JsonValue value = object.Find(keys[i]);
        if (!value.IsValid() || !value.IsNumber()) {
            return false;
        }

        auto number = value.TryGetDouble();
        if (!number || !math::IsFinite(number.Value())) {
            return false;
        }

        values[i] = static_cast<float>(number.Value());
    }

    out = {values[0], values[1], values[2], values[3]};
    return true;
}

Result<void> WriteHsv(JsonWriter& writer, LinearColor hsv) noexcept {
    auto written = writer.Key("h");
    if (written) {
        written = writer.Float(hsv.r);
    }

    if (written) {
        written = writer.Key("s");
    }

    if (written) {
        written = writer.Float(hsv.g);
    }

    if (written) {
        written = writer.Key("v");
    }

    if (written) {
        written = writer.Float(hsv.b);
    }

    if (written) {
        written = writer.Key("a");
    }

    if (written) {
        written = writer.Float(hsv.a);
    }

    return written;
}

} // namespace

bool IsValidColorThemeName(StringView name) noexcept {
    if (name.IsEmpty() || !name.IsValidUtf8()) {
        return false;
    }

    auto points = name.TryCountCodePoints();
    return points && points.Value() <= MaxThemeNameLength;
}

ColorThemeStore::ColorThemeStore(Allocator& allocator) noexcept
    : allocator_(allocator), themes_(allocator), recents_(allocator), changed_(allocator) {
    (void)EnsureDefaultTheme();
}

usize ColorThemeStore::ThemeCount() const noexcept {
    return themes_.Size();
}

const ColorTheme& ColorThemeStore::Theme(usize index) const noexcept {
    return themes_[index];
}

Span<const LinearColor> ColorThemeStore::Recents() const noexcept {
    return recents_.View();
}

Optional<usize> ColorThemeStore::CurrentTheme() const noexcept {
    return current_;
}

Result<void> ColorThemeStore::SelectTheme(Optional<usize> index) noexcept {
    if (index && index.Value() >= themes_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    current_ = index;
    Changed();
    return Result<void>::Success();
}

Result<bool> ColorThemeStore::AddColor(LinearColor hsv) noexcept {
    if (!current_ || !hsv.IsFinite()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    ColorTheme& theme = themes_[current_.Value()];
    if (!theme.colors.IsEmpty() && AreColorsNearlyEqual(theme.colors[0].hsv, hsv)) {
        return Result<bool>::Success(false);
    }

    ColorThemeColor color(allocator_);
    color.hsv = hsv;
    auto inserted = theme.colors.TryInsert(Move(color), 0);
    if (!inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    Changed();
    return Result<bool>::Success(true);
}

Result<void> ColorThemeStore::RemoveColor(usize theme, usize index) noexcept {
    if (theme >= themes_.Size() || index >= themes_[theme].colors.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto removed = themes_[theme].colors.TryRemoveAt(index);
    if (removed) {
        Changed();
    }

    return removed;
}

Result<void> ColorThemeStore::MoveColorToFront(usize theme, usize index) noexcept {
    if (theme >= themes_.Size() || index >= themes_[theme].colors.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ColorThemeColor>& colors = themes_[theme].colors;
    for (usize i = index; i > 0; --i) {
        ColorThemeColor swap = Move(colors[i]);
        colors[i] = Move(colors[i - 1]);
        colors[i - 1] = Move(swap);
    }

    Changed();
    return Result<void>::Success();
}

Result<void> ColorThemeStore::InsertColor(usize theme, usize index, LinearColor hsv,
                                          StringView label) noexcept {
    if (theme >= themes_.Size() || index > themes_[theme].colors.Size() || !hsv.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ColorThemeColor color(allocator_);
    color.hsv = hsv;
    auto inserted = color.label.TryAssign(label);
    if (inserted) {
        inserted = themes_[theme].colors.TryInsert(Move(color), index);
    }

    if (inserted) {
        Changed();
    }

    return inserted;
}

Result<void> ColorThemeStore::SetColorLabel(usize theme, usize index, StringView label) noexcept {
    if (theme >= themes_.Size() || index >= themes_[theme].colors.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto assigned = themes_[theme].colors[index].label.TryAssign(label);
    if (assigned) {
        Changed();
    }

    return assigned;
}

Result<void> ColorThemeStore::AddRecent(LinearColor hsv) noexcept {
    if (!hsv.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < recents_.Size(); ++i) {
        if (AreColorsNearlyEqual(recents_[i], hsv)) {
            (void)recents_.TryRemoveAt(i);
            break;
        }
    }

    auto inserted = recents_.TryInsert(hsv, 0);
    if (!inserted) {
        return inserted;
    }

    if (recents_.Size() > MaxRecentColors) {
        (void)recents_.TryRemoveAt(MaxRecentColors, recents_.Size() - MaxRecentColors);
    }

    Changed();
    return Result<void>::Success();
}

bool ColorThemeStore::HasThemeNamed(StringView name, Optional<usize> except) const noexcept {
    for (usize i = 0; i < themes_.Size(); ++i) {
        if ((!except || except.Value() != i) && themes_[i].name.View() == name) {
            return true;
        }
    }

    return false;
}

Result<void> ColorThemeStore::MakeUniqueName(String& out, StringView baseName,
                                             Optional<usize> except) const noexcept {
    // 겹치면 " N"을 붙인다(UE MakeUniqueThemeName — 새 테마·복제·이름 바꾸기 모두).
    for (uint32 number = 0;; ++number) {
        auto named = AppendNumbered(out, baseName, number);
        if (!named) {
            return named;
        }

        if (!HasThemeNamed(out.View(), except)) {
            return Result<void>::Success();
        }
    }
}

Result<usize> ColorThemeStore::AppendTheme(StringView baseName) noexcept {
    ColorTheme theme(allocator_);
    auto named = MakeUniqueName(theme.name, baseName, {});
    if (!named) {
        return Result<usize>::Failure(named.Error());
    }

    auto added = themes_.TryPushBack(Move(theme));
    if (!added) {
        return Result<usize>::Failure(added.Error());
    }

    return Result<usize>::Success(themes_.Size() - 1);
}

Result<void> ColorThemeStore::EnsureDefaultTheme() noexcept {
    if (!themes_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto added = AppendTheme(DefaultColorThemeName);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<usize> ColorThemeStore::CreateTheme() noexcept {
    auto added = AppendTheme(DefaultColorThemeName);
    if (added) {
        current_ = added.Value();
        Changed();
    }

    return added;
}

Result<usize> ColorThemeStore::DuplicateTheme(usize index) noexcept {
    if (index >= themes_.Size()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    // 원본 이름이 길면 " Copy"가 들어가게 앞에서 자른다.
    auto base = FitThemeName(themes_[index].name.View(), ColorThemeCopySuffix.ByteCount());
    if (!base) {
        return Result<usize>::Failure(base.Error());
    }

    StringBuilder<> name(allocator_);
    if (!name.TryAppend(base.Value()) || !name.TryAppend(ColorThemeCopySuffix)) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    auto added = AppendTheme(name.View());
    if (!added) {
        return added;
    }

    // 원본은 추가로 옮겨졌을 수 있어 번호로 다시 찾는다.
    const ColorTheme& source = themes_[index];
    ColorTheme& copy = themes_[added.Value()];
    for (const ColorThemeColor& color : source.colors) {
        ColorThemeColor cloned(allocator_);
        cloned.hsv = color.hsv;
        auto label = cloned.label.TryAssign(color.label.View());
        if (label) {
            label = copy.colors.TryPushBack(Move(cloned));
        }

        if (!label) {
            // 반쯤 복사한 테마를 남기지 않는다(다음 저장에 섞이지 않게).
            (void)themes_.TryRemoveAt(added.Value());
            return Result<usize>::Failure(label.Error());
        }
    }

    current_ = added.Value();
    Changed();
    return added;
}

Result<void> ColorThemeStore::RenameTheme(usize index, StringView name) noexcept {
    if (index >= themes_.Size() || !IsValidColorThemeName(name)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 다른 테마와 겹치면 " N"을 붙인다(UE 1203–1210행 MakeUniqueThemeName — 현재 테마는 이름으로
    // 저장하므로 겹치면 다시 읽을 때 다른 테마를 고른다).
    String unique(allocator_);
    auto assigned = MakeUniqueName(unique, name, index);
    if (assigned) {
        assigned = themes_[index].name.TryAssign(unique.View());
    }

    if (assigned) {
        Changed();
    }

    return assigned;
}

Result<void> ColorThemeStore::DeleteTheme(usize index) noexcept {
    if (index >= themes_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto removed = themes_.TryRemoveAt(index);
    if (!removed) {
        return removed;
    }

    // 지우면 늘 최근 색으로 간다(UE 1246–1259행).
    current_ = {};
    auto ensured = EnsureDefaultTheme();
    Changed();
    return ensured;
}

Result<void> ColorThemeStore::Serialize(String& out) const noexcept {
    StringBuilder<> text(allocator_);
    JsonWriter writer(text, {});
    auto written = writer.BeginObject();
    if (written) {
        written = writer.Key("version");
    }

    if (written) {
        written = writer.Int64(ColorThemeFormatVersion);
    }

    if (written) {
        written = writer.Key("currentTheme");
    }

    if (written) {
        written = current_ ? writer.String(themes_[current_.Value()].name.View()) : writer.Null();
    }

    if (written) {
        written = writer.Key("themes");
    }

    if (written) {
        written = writer.BeginArray();
    }

    for (usize t = 0; written && t < themes_.Size(); ++t) {
        const ColorTheme& theme = themes_[t];
        written = writer.BeginObject();
        if (written) {
            written = writer.Key("name");
        }

        if (written) {
            written = writer.String(theme.name.View());
        }

        if (written) {
            written = writer.Key("colors");
        }

        if (written) {
            written = writer.BeginArray();
        }

        for (usize c = 0; written && c < theme.colors.Size(); ++c) {
            written = writer.BeginObject();
            if (written) {
                written = WriteHsv(writer, theme.colors[c].hsv);
            }

            if (written) {
                written = writer.Key("label");
            }

            if (written) {
                written = writer.String(theme.colors[c].label.View());
            }

            if (written) {
                written = writer.EndObject();
            }
        }

        if (written) {
            written = writer.EndArray();
        }

        if (written) {
            written = writer.EndObject();
        }
    }

    if (written) {
        written = writer.EndArray();
    }

    if (written) {
        written = writer.Key("recents");
    }

    if (written) {
        written = writer.BeginArray();
    }

    for (usize r = 0; written && r < recents_.Size(); ++r) {
        written = writer.BeginObject();
        if (written) {
            written = WriteHsv(writer, recents_[r]);
        }

        if (written) {
            written = writer.EndObject();
        }
    }

    if (written) {
        written = writer.EndArray();
    }

    if (written) {
        written = writer.EndObject();
    }

    if (written) {
        written = writer.Finish();
    }

    if (!written) {
        return written;
    }

    return out.TryAssign(text.View());
}

Result<void> ColorThemeStore::Deserialize(StringView text) noexcept {
    JsonDocument document(allocator_);
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const JsonError error = document.Parse(text, options);
    const JsonValue root = document.Root();
    const JsonValue version =
        root.IsValid() && root.IsObject() ? root.Find("version") : JsonValue();
    const JsonValue themes = root.IsValid() && root.IsObject() ? root.Find("themes") : JsonValue();
    const JsonValue recents =
        root.IsValid() && root.IsObject() ? root.Find("recents") : JsonValue();
    auto versionNumber = version.IsValid() && version.IsNumber()
                             ? version.TryGetInt64()
                             : Result<int64>::Failure(ErrorCode::CorruptData);
    // 첫 실패의 원인이다(비면 문법 오류 — JSON 오류 문구로 남긴다).
    StringView cause;
    const auto fail = [&cause](StringView reason) noexcept {
        if (cause.IsEmpty()) {
            cause = reason;
        }

        return false;
    };
    bool valid = error.code == JsonErrorCode::None;
    if (valid && (!versionNumber || versionNumber.Value() != ColorThemeFormatVersion)) {
        valid = fail(CauseVersion);
    }

    if (valid &&
        !(themes.IsValid() && themes.IsArray() && recents.IsValid() && recents.IsArray())) {
        valid = fail(CauseShape);
    }

    Array<ColorTheme> loaded(allocator_);
    Array<LinearColor> loadedRecents(allocator_);
    Optional<usize> loadedCurrent{};
    for (usize t = 0; valid && t < themes.Size(); ++t) {
        const JsonValue entry = themes.At(t);
        const JsonValue name = entry.IsObject() ? entry.Find("name") : JsonValue();
        const JsonValue colors = entry.IsObject() ? entry.Find("colors") : JsonValue();
        if (!name.IsValid() || !name.IsString() || !IsValidColorThemeName(name.GetString())) {
            valid = fail(CauseThemeName);
            break;
        }

        if (!colors.IsValid() || !colors.IsArray()) {
            valid = fail(CauseThemeColors);
            break;
        }

        // 같은 이름은 손상이다(현재 테마를 이름으로 찾는다 — 이름 바꾸기도 겹치지 않게 한다).
        for (const ColorTheme& previous : loaded) {
            if (previous.name.View() == name.GetString()) {
                valid = fail(CauseDuplicateName);
                break;
            }
        }

        if (!valid) {
            break;
        }

        ColorTheme theme(allocator_);
        Array<LinearColor> seen(allocator_);
        valid = theme.name.TryAssign(name.GetString()).IsOk() || fail(CauseMemory);
        for (usize c = 0; valid && c < colors.Size(); ++c) {
            const JsonValue color = colors.At(c);
            ColorThemeColor item(allocator_);
            const JsonValue label = color.IsObject() ? color.Find("label") : JsonValue();
            if (!ReadHsv(color, item.hsv)) {
                valid = fail(CauseColor);
                break;
            }

            if (label.IsValid() && !label.IsString()) {
                valid = fail(CauseLabel);
                break;
            }

            // 근사 중복은 버린다(UE FindApproxColor). 파일 순서를 지킨다.
            if (ContainsNearly(seen.View(), item.hsv)) {
                continue;
            }

            valid = ((!label.IsValid() || item.label.TryAssign(label.GetString()).IsOk()) &&
                     seen.TryPushBack(item.hsv).IsOk() &&
                     theme.colors.TryPushBack(Move(item)).IsOk()) ||
                    fail(CauseMemory);
        }

        valid = valid && (loaded.TryPushBack(Move(theme)).IsOk() || fail(CauseMemory));
    }

    for (usize r = 0; valid && r < recents.Size(); ++r) {
        LinearColor hsv;
        if (!ReadHsv(recents.At(r), hsv)) {
            valid = fail(CauseColor);
            break;
        }

        if (loadedRecents.Size() < MaxRecentColors && !ContainsNearly(loadedRecents.View(), hsv)) {
            valid = loadedRecents.TryPushBack(hsv).IsOk() || fail(CauseMemory);
        }
    }

    if (valid) {
        const JsonValue current = root.Find("currentTheme");
        if (current.IsValid() && current.IsString()) {
            for (usize t = 0; t < loaded.Size(); ++t) {
                if (loaded[t].name.View() == current.GetString()) {
                    loadedCurrent = t;
                    break;
                }
            }
        }
    }

    if (!valid) {
        // 기본 상태로 시작하고 원본을 덮어쓰지 않도록 표지를 켠다(25.7절).
        themes_.Clear();
        recents_.Clear();
        current_ = {};
        corruptSource_ = true;
        (void)EnsureDefaultTheme();
        if (cause.IsEmpty()) {
            Log::Warning(LogColorThemes,
                         "Color theme data is not valid JSON5 ({Error} at line {Line}); starting "
                         "with the default theme",
                         JsonErrorMessage(error.code, JsonSyntax::Json5),
                         static_cast<uint64>(error.position.line));
        } else {
            Log::Warning(LogColorThemes,
                         "Color theme data is corrupt ({Cause}); starting with the default theme",
                         cause);
        }

        Changed();
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    themes_ = Move(loaded);
    recents_ = Move(loadedRecents);
    current_ = loadedCurrent;
    corruptSource_ = false;
    auto ensured = EnsureDefaultTheme();
    Changed();
    return ensured;
}

bool ColorThemeStore::HasUnsavedCorruptSource() const noexcept {
    return corruptSource_;
}

void ColorThemeStore::ClearCorruptSource() noexcept {
    corruptSource_ = false;
}

uint64 ColorThemeStore::Revision() const noexcept {
    return revision_;
}

Result<DelegateHandle> ColorThemeStore::AddOnChanged(Delegate<void()>&& callback) noexcept {
    return changed_.TryAdd(Move(callback));
}

void ColorThemeStore::RemoveOnChanged(DelegateHandle handle) noexcept {
    (void)changed_.Remove(handle);
}

void ColorThemeStore::Changed() noexcept {
    ++revision_;
    changed_.Broadcast();
}

} // namespace rocks::ui
