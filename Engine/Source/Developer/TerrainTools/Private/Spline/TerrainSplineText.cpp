// 복사한 spline의 글(Docs/Design/Terrain 8.12.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineText.h>

namespace rocks {

namespace {

// 키의 뜻이 바뀌면 올린다.
constexpr uint64 SplineTextVersion = 1;
constexpr StringView SplineTextKey = "terrainSplines";
constexpr StringView SplineTextQuotedKey = "\"terrainSplines\"";
constexpr StringView SplineTextPoints = "points";
constexpr StringView SplineTextSegments = "segments";
constexpr StringView SplineTextLocation = "location";
constexpr StringView SplineTextRotation = "rotation";
constexpr StringView SplineTextStart = "start";
constexpr StringView SplineTextEnd = "end";
constexpr StringView SplineTextLayer = "layerName";
constexpr usize SplineTextAxes = 3;

template <typename Values>
struct SplineTextFloat {
    StringView key;
    float Values::* field;
};

struct SplineTextFlag {
    StringView key;
    bool TerrainSplineSegmentValues::* field;
};

constexpr SplineTextFloat<TerrainSplinePointValues> SplineTextPointFloats[] = {
    {"width", &TerrainSplinePointValues::width},
    {"layerWidthRatio", &TerrainSplinePointValues::layerWidthRatio},
    {"sideFalloff", &TerrainSplinePointValues::sideFalloff},
    {"leftSideFalloffFactor", &TerrainSplinePointValues::leftSideFalloffFactor},
    {"rightSideFalloffFactor", &TerrainSplinePointValues::rightSideFalloffFactor},
    {"leftSideLayerFalloffFactor", &TerrainSplinePointValues::leftSideLayerFalloffFactor},
    {"rightSideLayerFalloffFactor", &TerrainSplinePointValues::rightSideLayerFalloffFactor},
    {"endFalloff", &TerrainSplinePointValues::endFalloff}};

constexpr SplineTextFloat<TerrainSplineSegmentValues> SplineTextSegmentFloats[] = {
    {"startTangentLength", &TerrainSplineSegmentValues::startTangentLength},
    {"endTangentLength", &TerrainSplineSegmentValues::endTangentLength}};

constexpr SplineTextFlag SplineTextSegmentFlags[] = {
    {"raisesTerrain", &TerrainSplineSegmentValues::raisesTerrain},
    {"lowersTerrain", &TerrainSplineSegmentValues::lowersTerrain}};

// --- 쓰기. 중간의 실패는 writer가 기억해 Finish가 준다.

void WriteSplineAxes(JsonWriter& writer, StringView key, double x, double y, double z) noexcept {
    (void)writer.Key(key);
    (void)writer.BeginArray();
    (void)writer.Double(x);
    (void)writer.Double(y);
    (void)writer.Double(z);
    (void)writer.EndArray();
}

void WriteSplinePoint(JsonWriter& writer, const TerrainSplinePointValues& point) noexcept {
    (void)writer.BeginObject();
    WriteSplineAxes(writer, SplineTextLocation, point.location.x, point.location.y,
                    point.location.z);
    WriteSplineAxes(writer, SplineTextRotation, point.rotation.pitch, point.rotation.yaw,
                    point.rotation.roll);
    for (const auto& number : SplineTextPointFloats) {
        (void)writer.Key(number.key);
        (void)writer.Float(point.*number.field);
    }

    (void)writer.EndObject();
}

Result<void> WriteSplineSegment(JsonWriter& writer, const TerrainSplineSegmentValues& segment,
                                NamePool& names) noexcept {
    (void)writer.BeginObject();
    (void)writer.Key(SplineTextStart);
    (void)writer.UInt64(segment.startPoint);
    (void)writer.Key(SplineTextEnd);
    (void)writer.UInt64(segment.endPoint);
    for (const auto& number : SplineTextSegmentFloats) {
        (void)writer.Key(number.key);
        (void)writer.Float(segment.*number.field);
    }

    if (!segment.layerName.IsNone()) {
        auto layer = names.Acquire(segment.layerName);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        (void)writer.Key(SplineTextLayer);
        (void)writer.String(layer.Value().View());
    }

    for (const SplineTextFlag& flag : SplineTextSegmentFlags) {
        (void)writer.Key(flag.key);
        (void)writer.Bool(segment.*flag.field);
    }

    return writer.EndObject();
}

bool CanWriteSplines(const TerrainSplineNetwork& network) noexcept {
    for (const TerrainSplinePointValues& point : network.points) {
        if (point.isMissing) {
            return false;
        }
    }

    for (const TerrainSplineSegmentValues& segment : network.segments) {
        if (segment.startPoint >= network.points.Size() ||
            segment.endPoint >= network.points.Size()) {
            return false;
        }
    }

    return true;
}

// --- 읽기

Result<void> CorruptSplineText() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

Result<void> ReadSplineAxes(JsonValue value, double& x, double& y, double& z) noexcept {
    if (!value.IsArray() || value.Size() != SplineTextAxes) {
        return CorruptSplineText();
    }

    double* const axes[SplineTextAxes] = {&x, &y, &z};
    for (usize axis = 0; axis < SplineTextAxes; ++axis) {
        const auto number = value.At(axis).TryGetDouble();
        if (!number) {
            return CorruptSplineText();
        }

        *axes[axis] = number.Value();
    }

    return Result<void>::Success();
}

// key가 numbers의 것이면 값을 읽고 참이다.
template <typename Values, usize Count>
Result<bool> ReadSplineFloat(StringView key, JsonValue value,
                             const SplineTextFloat<Values> (&numbers)[Count],
                             Values& out) noexcept {
    for (const SplineTextFloat<Values>& number : numbers) {
        if (key != number.key) {
            continue;
        }

        const auto read = value.IsNumber() ? TryParseFloat(value.RawNumber())
                                           : Result<float>::Failure(ErrorCode::CorruptData);
        if (!read) {
            return Result<bool>::Failure(ErrorCode::CorruptData);
        }

        out.*number.field = read.Value();
        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

Result<void> ReadSplinePoint(JsonValue value, TerrainSplinePointValues& out) noexcept {
    if (!value.IsObject()) {
        return CorruptSplineText();
    }

    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const JsonValue member = value.ValueAt(index);
        Result<void> read = Result<void>::Success();
        if (key == SplineTextLocation) {
            read = ReadSplineAxes(member, out.location.x, out.location.y, out.location.z);
        } else if (key == SplineTextRotation) {
            read = ReadSplineAxes(member, out.rotation.pitch, out.rotation.yaw, out.rotation.roll);
        } else if (const auto number = ReadSplineFloat(key, member, SplineTextPointFloats, out);
                   !number || !number.Value()) {
            read = CorruptSplineText();
        }

        if (!read) {
            return read;
        }
    }

    return TerrainSplinePoint::IsValid(out) ? Result<void>::Success() : CorruptSplineText();
}

Result<void> ReadSplineEnd(JsonValue value, uint32& out) noexcept {
    const auto number =
        value.IsNumber() ? value.TryGetUInt64() : Result<uint64>::Failure(ErrorCode::CorruptData);
    if (!number) {
        return CorruptSplineText();
    }

    // 상한을 넘는 번호의 점은 없다. segment는 버려진다.
    out = number.Value() < TerrainSplineSegmentValues::NoPoint
              ? static_cast<uint32>(number.Value())
              : TerrainSplineSegmentValues::NoPoint;
    return Result<void>::Success();
}

Result<void> ReadSplineLayer(JsonValue value, NamePool& names, Name& out) noexcept {
    if (!value.IsString()) {
        return CorruptSplineText();
    }

    if (value.GetString().IsEmpty()) {
        out = Name{};
        return Result<void>::Success();
    }

    const auto name = names.TryIntern(value.GetString());
    if (!name) {
        return name.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(name.Error())
                                                      : CorruptSplineText();
    }

    out = name.Value();
    return Result<void>::Success();
}

Result<void> ReadSplineFlag(StringView key, JsonValue value,
                            TerrainSplineSegmentValues& out) noexcept {
    for (const SplineTextFlag& flag : SplineTextSegmentFlags) {
        if (key == flag.key && value.IsBool()) {
            out.*flag.field = value.GetBool();
            return Result<void>::Success();
        }
    }

    return CorruptSplineText();
}

Result<void> ReadSplineSegment(JsonValue value, NamePool& names,
                               TerrainSplineSegmentValues& out) noexcept {
    if (!value.IsObject()) {
        return CorruptSplineText();
    }

    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const JsonValue member = value.ValueAt(index);
        Result<void> read = Result<void>::Success();
        if (key == SplineTextStart) {
            read = ReadSplineEnd(member, out.startPoint);
        } else if (key == SplineTextEnd) {
            read = ReadSplineEnd(member, out.endPoint);
        } else if (key == SplineTextLayer) {
            read = ReadSplineLayer(member, names, out.layerName);
        } else {
            const auto number = ReadSplineFloat(key, member, SplineTextSegmentFloats, out);
            if (!number) {
                read = Result<void>::Failure(number.Error());
            } else if (!number.Value()) {
                read = ReadSplineFlag(key, member, out);
            }
        }

        if (!read) {
            return read;
        }
    }

    return math::IsFinite(out.startTangentLength) && math::IsFinite(out.endTangentLength)
               ? Result<void>::Success()
               : CorruptSplineText();
}

// 두 점이 다르고 모두 있는, 처음 나온 이음인지다.
Result<bool> IsNewSplineJoin(const TerrainSplineSegmentValues& segment, usize pointCount,
                             HashSet<uint64>& joined) noexcept {
    constexpr uint32 HighShift = 32;
    const uint32 low = math::Min(segment.startPoint, segment.endPoint);
    const uint32 high = math::Max(segment.startPoint, segment.endPoint);
    if (low == high || high >= pointCount) {
        return Result<bool>::Success(false);
    }

    const uint64 pair = (static_cast<uint64>(high) << HighShift) | low;
    if (joined.Contains(pair)) {
        return Result<bool>::Success(false);
    }

    auto added = joined.Add(pair);
    return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
}

// 키가 셋뿐인 바른 헤더인지다.
bool IsSplineRoot(JsonValue root) noexcept {
    if (!root.IsObject()) {
        return false;
    }

    const JsonValue version = root.Find(SplineTextKey);
    const auto number = version.IsValid() && version.IsNumber()
                            ? version.TryGetUInt64()
                            : Result<uint64>::Failure(ErrorCode::CorruptData);
    if (!number || number.Value() != SplineTextVersion) {
        return false;
    }

    usize known = 1;
    for (usize index = 0; index < root.Size(); ++index) {
        const StringView key = root.KeyAt(index);
        const bool isList = key == SplineTextPoints || key == SplineTextSegments;
        known += isList && root.ValueAt(index).IsArray() ? 1 : 0;
    }

    return known == root.Size();
}

} // namespace

bool TerrainSplineText::IsSplineText(StringView text) noexcept {
    const StringView trimmed = text.TrimAscii();
    if (!trimmed.StartsWith("{", StringComparison::CaseSensitive)) {
        return false;
    }

    return trimmed.SliceBytes(1, trimmed.ByteCount() - 1)
        .TrimAscii()
        .StartsWith(SplineTextQuotedKey, StringComparison::CaseSensitive);
}

Result<String> TerrainSplineText::Write(const TerrainSplineNetwork& network,
                                        NamePool& names) noexcept {
    if (!CanWriteSplines(network)) {
        return Result<String>::Failure(ErrorCode::InvalidArgument);
    }

    if (network.points.Size() + network.segments.Size() > MaxObjects) {
        return Result<String>::Failure(ErrorCode::CapacityExceeded);
    }

    StringBuilder<> text(TerrainAllocator());
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(text, options);
    (void)writer.BeginObject();
    (void)writer.Key(SplineTextKey);
    (void)writer.UInt64(SplineTextVersion);
    (void)writer.Key(SplineTextPoints);
    (void)writer.BeginArray();
    for (const TerrainSplinePointValues& point : network.points) {
        WriteSplinePoint(writer, point);
    }

    (void)writer.EndArray();
    (void)writer.Key(SplineTextSegments);
    (void)writer.BeginArray();
    for (const TerrainSplineSegmentValues& segment : network.segments) {
        if (auto written = WriteSplineSegment(writer, segment, names); !written) {
            return Result<String>::Failure(written.Error());
        }
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    if (auto finished = writer.Finish(); !finished) {
        return Result<String>::Failure(finished.Error());
    }

    if (text.View().ByteCount() > MaxBytes) {
        return Result<String>::Failure(ErrorCode::CapacityExceeded);
    }

    String out(TerrainAllocator());
    auto copied = out.TryAssign(text.View());
    return copied ? Result<String>::Success(Move(out)) : Result<String>::Failure(copied.Error());
}

Result<TerrainSplineNetwork> TerrainSplineText::Read(StringView text, NamePool& names,
                                                     usize& droppedSegments) noexcept {
    using ReadResult = Result<TerrainSplineNetwork>;
    droppedSegments = 0;
    if (text.ByteCount() > MaxBytes) {
        return ReadResult::Failure(ErrorCode::CapacityExceeded);
    }

    JsonDocument document(TerrainAllocator());
    if (const JsonError parsed = document.Parse(text); !parsed.Succeeded()) {
        return ReadResult::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                       ? ErrorCode::OutOfMemory
                                       : ErrorCode::CorruptData);
    }

    const JsonValue root = document.Root();
    if (!IsSplineRoot(root)) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    const JsonValue points = root.Find(SplineTextPoints);
    const JsonValue segments = root.Find(SplineTextSegments);
    const usize pointCount = points.IsValid() ? points.Size() : 0;
    const usize segmentCount = segments.IsValid() ? segments.Size() : 0;
    if (pointCount + segmentCount > MaxObjects) {
        return ReadResult::Failure(ErrorCode::CapacityExceeded);
    }

    TerrainSplineNetwork network;
    for (usize index = 0; index < pointCount; ++index) {
        TerrainSplinePointValues point;
        auto read = ReadSplinePoint(points.At(index), point);
        if (read) {
            read = network.points.TryPushBack(point);
        }

        if (!read) {
            return ReadResult::Failure(read.Error());
        }
    }

    HashSet<uint64> joined(TerrainAllocator());
    for (usize index = 0; index < segmentCount; ++index) {
        TerrainSplineSegmentValues segment;
        if (auto read = ReadSplineSegment(segments.At(index), names, segment); !read) {
            return ReadResult::Failure(read.Error());
        }

        const auto isNew = IsNewSplineJoin(segment, pointCount, joined);
        if (!isNew) {
            return ReadResult::Failure(isNew.Error());
        }

        if (!isNew.Value()) {
            ++droppedSegments;
            continue;
        }

        if (auto added = network.segments.TryPushBack(segment); !added) {
            return ReadResult::Failure(added.Error());
        }
    }

    return ReadResult::Success(Move(network));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
