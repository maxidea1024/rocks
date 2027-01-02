#include "CurveKeyClipboard.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>

namespace rocks::ui {

namespace {

// 곡선 키인지 알아보는 글자다. 형식을 바꾸면 번호를 올린다.
constexpr StringView CurveClipboardFormat = "RocksCurveKeys";
constexpr int64 CurveClipboardVersion = 1;
// 키 하나의 칸 수다: 시간, 값, 보간, 접선 방식, 가중치 방식, 접선 둘, 가중치 둘.
constexpr usize CurveClipboardKeyFields = 9;

Result<void> WriteCurveKey(JsonWriter& writer, const CurveKeyView& key) noexcept {
    const double fields[CurveClipboardKeyFields] = {
        key.time,
        key.value,
        static_cast<double>(static_cast<uint8>(key.shape.interp)),
        static_cast<double>(static_cast<uint8>(key.shape.tangentMode)),
        static_cast<double>(static_cast<uint8>(key.shape.tangentWeight)),
        static_cast<double>(key.shape.arriveTangent),
        static_cast<double>(key.shape.leaveTangent),
        static_cast<double>(key.shape.arriveWeight),
        static_cast<double>(key.shape.leaveWeight)};
    auto written = writer.BeginArray();
    for (usize i = 0; written && i < CurveClipboardKeyFields; ++i) {
        written = writer.Double(fields[i]);
    }

    return written ? writer.EndArray() : Move(written);
}

Result<void> WriteCurveKeyList(JsonWriter& writer, const CurveKeyList& curve) noexcept {
    auto written = writer.BeginObject();
    if (written) {
        written = writer.Key("name");
    }

    if (written) {
        written = writer.String(curve.name.View());
    }

    if (written) {
        written = writer.Key("keys");
    }

    if (written) {
        written = writer.BeginArray();
    }

    for (usize i = 0; written && i < curve.keys.Size(); ++i) {
        written = WriteCurveKey(writer, curve.keys[i]);
    }

    if (written) {
        written = writer.EndArray();
    }

    return written ? writer.EndObject() : Move(written);
}

// 0부터 last까지의 열거 번호인지다.
template <typename Enum>
bool ReadCurveEnum(double field, Enum last, Enum& out) noexcept {
    const auto limit = static_cast<double>(static_cast<uint8>(last));
    if (!(field >= 0 && field <= limit) || math::Floor(field) != field) {
        return false;
    }

    out = static_cast<Enum>(static_cast<uint8>(field));
    return true;
}

bool ReadCurveKey(JsonValue value, CurveKeyView& key) noexcept {
    if (!value.IsArray() || value.Size() != CurveClipboardKeyFields) {
        return false;
    }

    double fields[CurveClipboardKeyFields] = {};
    for (usize i = 0; i < CurveClipboardKeyFields; ++i) {
        const JsonValue field = value.At(i);
        const auto number = field.IsNumber() ? field.TryGetDouble()
                                             : Result<double>::Failure(ErrorCode::CorruptData);
        // 곡선은 float로 담는다.
        if (!number || !math::IsFinite(static_cast<float>(number.Value()))) {
            return false;
        }

        fields[i] = number.Value();
    }

    key.time = fields[0];
    key.value = fields[1];
    key.shape.arriveTangent = static_cast<float>(fields[5]);
    key.shape.leaveTangent = static_cast<float>(fields[6]);
    key.shape.arriveWeight = static_cast<float>(fields[7]);
    key.shape.leaveWeight = static_cast<float>(fields[8]);
    return ReadCurveEnum(fields[2], CurveInterp::Cubic, key.shape.interp) &&
           ReadCurveEnum(fields[3], CurveTangentMode::Break, key.shape.tangentMode) &&
           ReadCurveEnum(fields[4], CurveTangentWeight::Both, key.shape.tangentWeight);
}

Result<void> ReadCurveKeyList(JsonValue value, CurveKeyList& curve) noexcept {
    const JsonValue name = value.IsObject() ? value.Find("name") : JsonValue();
    const JsonValue keys = value.IsObject() ? value.Find("keys") : JsonValue();
    if (!name.IsValid() || !name.IsString() || !keys.IsValid() || !keys.IsArray() ||
        keys.Size() == 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto named = curve.name.TryAssign(name.GetString()); !named) {
        return named;
    }

    if (auto reserved = curve.keys.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (usize i = 0; i < keys.Size(); ++i) {
        CurveKeyView key;
        if (!ReadCurveKey(keys.At(i), key)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        (void)curve.keys.TryPushBack(key);
    }

    curve.keys.Sort([](const CurveKeyView& left, const CurveKeyView& right) noexcept {
        return left.time < right.time;
    });
    return Result<void>::Success();
}

} // namespace

Result<void> CurveKeyClipboard::Write(StringBuilderBase& out) const noexcept {
    JsonWriter writer(out, {.compact = true});
    auto written = writer.BeginObject();
    if (written) {
        written = writer.Key("format");
    }

    if (written) {
        written = writer.String(CurveClipboardFormat);
    }

    if (written) {
        written = writer.Key("version");
    }

    if (written) {
        written = writer.Int64(CurveClipboardVersion);
    }

    if (written) {
        written = writer.Key("absolute");
    }

    if (written) {
        written = writer.Bool(absolute);
    }

    if (written) {
        written = writer.Key("curves");
    }

    if (written) {
        written = writer.BeginArray();
    }

    for (usize i = 0; written && i < curves.Size(); ++i) {
        written = WriteCurveKeyList(writer, curves[i]);
    }

    if (written) {
        written = writer.EndArray();
    }

    if (written) {
        written = writer.EndObject();
    }

    return written ? writer.Finish() : Move(written);
}

Result<bool> CurveKeyClipboard::Read(StringView text) noexcept {
    absolute = false;
    curves.Clear();
    // 남의 글을 통째로 분석하지 않는다.
    if (!text.Contains(CurveClipboardFormat, StringComparison::CaseSensitive)) {
        return Result<bool>::Success(false);
    }

    JsonDocument document(curves.GetAllocator());
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Result<bool>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    const JsonValue root = document.Root();
    const JsonValue format = root.IsObject() ? root.Find("format") : JsonValue();
    if (!format.IsValid() || !format.IsString() || format.GetString() != CurveClipboardFormat) {
        return Result<bool>::Success(false);
    }

    const JsonValue version = root.Find("version");
    const JsonValue whole = root.Find("absolute");
    const JsonValue list = root.Find("curves");
    const auto number = version.IsValid() && version.IsNumber()
                            ? version.TryGetInt64()
                            : Result<int64>::Failure(ErrorCode::CorruptData);
    if (!number || number.Value() != CurveClipboardVersion || !whole.IsValid() || !whole.IsBool() ||
        !list.IsValid() || !list.IsArray() || list.Size() == 0) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    Result<void> read = curves.TryReserve(list.Size());
    for (usize i = 0; read && i < list.Size(); ++i) {
        CurveKeyList curve(curves.GetAllocator());
        read = ReadCurveKeyList(list.At(i), curve);
        if (read) {
            read = curves.TryPushBack(Move(curve));
        }
    }

    if (!read) {
        curves.Clear();
        return Result<bool>::Failure(read.Error());
    }

    absolute = whole.GetBool();
    return Result<bool>::Success(true);
}

Optional<Interval<double>> CurveKeyClipboard::TimeRange() const noexcept {
    Optional<Interval<double>> range;
    for (const CurveKeyList& curve : curves) {
        for (const CurveKeyView& key : curve.keys) {
            range =
                range ? range->ExpandedToInclude(key.time) : Interval<double>(key.time, key.time);
        }
    }

    return range;
}

} // namespace rocks::ui
