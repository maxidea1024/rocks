#include "AnimationCompositionSegmentText.h"

#include "../JsonFloat.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <ToolElements/Editing/JsonMarker.h>

// {"rocksAnimationCompositionSegments":1,"segments":[{"clip":"…","clipStartTime":0.0,
//   "clipEndTime":1.0,"playRate":1.0,"loopCount":1}]}
namespace rocks::editor {

namespace animation_composition_segment_text {

using Copied = AnimationCompositionCopiedSegment;

constexpr StringView MarkerKey = "rocksAnimationCompositionSegments";
constexpr StringView SegmentsKey = "segments";
constexpr StringView ClipKey = "clip";
constexpr StringView StartKey = "clipStartTime";
constexpr StringView EndKey = "clipEndTime";
constexpr StringView RateKey = "playRate";
constexpr StringView LoopKey = "loopCount";
constexpr int64 TextVersion = 1;

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

bool ReadCount(const JsonValue& value, uint32& out) noexcept {
    if (!value.IsNumber()) {
        return false;
    }

    const auto number = value.TryGetInt64();
    if (!number || number.Value() < 0 ||
        number.Value() > static_cast<int64>(NumericLimits<uint32>::Max())) {
        return false;
    }

    out = static_cast<uint32>(number.Value());
    return true;
}

Result<void> ReadSegment(const JsonValue& value, Array<Copied>& out) noexcept {
    const JsonValue clip = value.IsObject() ? value.Find(ClipKey) : JsonValue();
    if (!clip.IsString()) {
        return Corrupt();
    }

    const auto id = AssetId::TryParse(clip.GetString());
    Copied segment;
    if (!id || id.Value().IsNull() ||
        !ReadJsonFloat(value.Find(StartKey), segment.value.clipStartTime) ||
        !ReadJsonFloat(value.Find(EndKey), segment.value.clipEndTime) ||
        !ReadJsonFloat(value.Find(RateKey), segment.value.playRate) ||
        !ReadCount(value.Find(LoopKey), segment.value.loopCount)) {
        return Corrupt();
    }

    segment.clip = id.Value();
    return out.TryPushBack(segment);
}

Result<void> Read(const JsonValue& root, Array<Copied>& out) noexcept {
    const JsonValue version = root.IsObject() ? root.Find(MarkerKey) : JsonValue();
    if (!version.IsNumber()) {
        return Corrupt();
    }

    if (const auto number = version.TryGetInt64(); !number || number.Value() != TextVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const JsonValue segments = root.Find(SegmentsKey);
    if (!segments.IsArray() || segments.Size() == 0 ||
        segments.Size() > MaxCopiedAnimationCompositionSegments) {
        return Corrupt();
    }

    for (usize index = 0; index < segments.Size(); ++index) {
        if (auto read = ReadSegment(segments.At(index), out); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

bool IsWritable(const Copied& segment) noexcept {
    const AnimationCompositionSegment& value = segment.value;
    return !segment.clip.IsNull() && math::IsFinite(value.clipStartTime) &&
           math::IsFinite(value.clipEndTime) && math::IsFinite(value.playRate);
}

} // namespace animation_composition_segment_text

Result<void>
WriteAnimationCompositionSegmentText(Span<const AnimationCompositionCopiedSegment> segments,
                                     StringBuilderBase& out) noexcept {
    using namespace animation_composition_segment_text;
    bool isWritable =
        !segments.IsEmpty() && segments.Size() <= MaxCopiedAnimationCompositionSegments;
    for (const Copied& segment : segments) {
        isWritable = isWritable && IsWritable(segment);
    }

    if (!isWritable) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 쓰기 오류는 writer가 기억하고 Finish가 준다.
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    (void)writer.BeginObject();
    (void)writer.Key(MarkerKey);
    (void)writer.Int64(TextVersion);
    (void)writer.Key(SegmentsKey);
    (void)writer.BeginArray();
    for (const Copied& segment : segments) {
        StringBuilder<> id(out.GetAllocator());
        if (auto written = id.TryAppendFormat("{}", segment.clip); !written) {
            return written;
        }

        (void)writer.BeginObject();
        (void)writer.Key(ClipKey);
        (void)writer.String(id.View());
        (void)writer.Key(StartKey);
        (void)writer.Float(segment.value.clipStartTime);
        (void)writer.Key(EndKey);
        (void)writer.Float(segment.value.clipEndTime);
        (void)writer.Key(RateKey);
        (void)writer.Float(segment.value.playRate);
        (void)writer.Key(LoopKey);
        (void)writer.Int64(segment.value.loopCount);
        (void)writer.EndObject();
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    return writer.Finish();
}

bool IsAnimationCompositionSegmentText(StringView text) noexcept {
    return ui::StartsWithJsonKey(text, animation_composition_segment_text::MarkerKey);
}

Result<void>
ReadAnimationCompositionSegmentText(StringView text,
                                    Array<AnimationCompositionCopiedSegment>& out) noexcept {
    using namespace animation_composition_segment_text;
    out.Clear();
    JsonDocument document(out.GetAllocator());
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    auto read = Read(document.Root(), out);
    if (!read) {
        out.Clear();
    }

    return read;
}

} // namespace rocks::editor
