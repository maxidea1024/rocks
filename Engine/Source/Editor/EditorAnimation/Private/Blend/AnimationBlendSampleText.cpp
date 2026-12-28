#include "AnimationBlendSampleText.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <ToolElements/Editing/JsonMarker.h>

// {"rocksAnimationBlendSample":1,"clip":"…","rateScale":1.0,"useSingleFrame":false,
//   "singleFrameTime":0.0,"includeInAnalyzeAll":true}
namespace rocks::editor {

namespace animation_blend_sample_text {

using Copied = Result<AnimationBlendCopiedSample>;

constexpr StringView MarkerKey = "rocksAnimationBlendSample";
constexpr StringView ClipKey = "clip";
constexpr StringView RateKey = "rateScale";
constexpr StringView SingleFrameKey = "useSingleFrame";
constexpr StringView FrameTimeKey = "singleFrameTime";
constexpr StringView AnalyzeKey = "includeInAnalyzeAll";
constexpr int64 TextVersion = 1;

// float로 줄일 수 있는 수를 읽는다.
bool ReadFloat(const JsonValue& value, float& out) noexcept {
    const auto number = value.TryGetDouble();
    if (!number ||
        !(math::Abs(number.Value()) <= static_cast<double>(NumericLimits<float>::Max()))) {
        return false;
    }

    out = static_cast<float>(number.Value());
    return true;
}

Copied Read(const JsonValue& root) noexcept {
    const JsonValue version = root.Find(MarkerKey);
    if (!version.IsNumber()) {
        return Copied::Failure(ErrorCode::CorruptData);
    }

    if (const auto number = version.TryGetInt64(); !number || number.Value() != TextVersion) {
        return Copied::Failure(ErrorCode::Unsupported);
    }

    const JsonValue clip = root.Find(ClipKey);
    const JsonValue useSingleFrame = root.Find(SingleFrameKey);
    const JsonValue analyze = root.Find(AnalyzeKey);
    if (!clip.IsString() || !useSingleFrame.IsBool() || !analyze.IsBool()) {
        return Copied::Failure(ErrorCode::CorruptData);
    }

    const auto id = AssetId::TryParse(clip.GetString());
    AnimationBlendCopiedSample out;
    if (!id || !ReadFloat(root.Find(RateKey), out.value.rateScale) ||
        !ReadFloat(root.Find(FrameTimeKey), out.value.singleFrameTime)) {
        return Copied::Failure(ErrorCode::CorruptData);
    }

    out.clip = id.Value();
    out.value.useSingleFrame = useSingleFrame.GetBool();
    out.value.includeInAnalyzeAll = analyze.GetBool();
    return Copied::Success(out);
}

} // namespace animation_blend_sample_text

Result<void> WriteAnimationBlendSampleText(const AnimationBlendCopiedSample& sample,
                                           StringBuilderBase& out) noexcept {
    using namespace animation_blend_sample_text;
    const AnimationBlendSample& value = sample.value;
    if (!math::IsFinite(value.rateScale) || !math::IsFinite(value.singleFrameTime)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<> id(out.GetAllocator());
    if (auto written = id.TryAppendFormat("{}", sample.clip); !written) {
        return written;
    }

    // 쓰기 오류는 writer가 기억하고 Finish가 준다.
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    (void)writer.BeginObject();
    (void)writer.Key(MarkerKey);
    (void)writer.Int64(TextVersion);
    (void)writer.Key(ClipKey);
    (void)writer.String(id.View());
    (void)writer.Key(RateKey);
    (void)writer.Float(value.rateScale);
    (void)writer.Key(SingleFrameKey);
    (void)writer.Bool(value.useSingleFrame);
    (void)writer.Key(FrameTimeKey);
    (void)writer.Float(value.singleFrameTime);
    (void)writer.Key(AnalyzeKey);
    (void)writer.Bool(value.includeInAnalyzeAll);
    (void)writer.EndObject();
    return writer.Finish();
}

bool IsAnimationBlendSampleText(StringView text) noexcept {
    return ui::StartsWithJsonKey(text, animation_blend_sample_text::MarkerKey);
}

Result<AnimationBlendCopiedSample> ReadAnimationBlendSampleText(StringView text,
                                                                Allocator& allocator) noexcept {
    using namespace animation_blend_sample_text;
    JsonDocument document(allocator);
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Copied::Failure(error.code == JsonErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                        : ErrorCode::CorruptData);
    }

    return document.Root().IsObject() ? Read(document.Root())
                                      : Copied::Failure(ErrorCode::CorruptData);
}

} // namespace rocks::editor
