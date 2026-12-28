#include "CurveInfoClip.h"

#include "../NoneName.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <ToolElements/Editing/JsonMarker.h>

// {"rocksCurves":1,"curves":[{"name":"Smile","morph":true,"material":false,"maxLod":255,
//   "bones":["head",""]}]}
// 빈 본의 이름은 빈 글이다.
namespace rocks::editor {

namespace curve_info_clip_file {

namespace {

constexpr StringView MarkerKey = "rocksCurves";
constexpr int64 TextVersion = 1;
constexpr int64 LastLod = NumericLimits<uint8>::Max();

Result<void> WriteName(JsonWriter& writer, Name name, NamePool& names) noexcept {
    if (name.IsNone()) {
        return writer.String("");
    }

    const auto text = names.Acquire(name);
    return text ? writer.String(text.Value().View()) : Result<void>::Failure(text.Error());
}

// 쓰기 오류는 writer가 기억하고 Finish가 준다.
Result<void> WriteCurve(JsonWriter& writer, const SkeletonCurveInfo& curve,
                        NamePool& names) noexcept {
    (void)writer.BeginObject();
    (void)writer.Key("name");
    if (auto written = WriteName(writer, curve.name, names); !written) {
        return written;
    }

    (void)writer.Key("morph");
    (void)writer.Bool(curve.isMorphTarget);
    (void)writer.Key("material");
    (void)writer.Bool(curve.isMaterial);
    (void)writer.Key("maxLod");
    (void)writer.Int64(curve.maxLod);
    (void)writer.Key("bones");
    (void)writer.BeginArray();
    for (const Name bone : curve.linkedBones) {
        if (auto written = WriteName(writer, bone, names); !written) {
            return written;
        }
    }

    (void)writer.EndArray();
    return writer.EndObject();
}

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 저장할 수 없는 글은 이름이 될 수 없다. 앞뒤의 빈칸은 그대로 받는다: 가져온 에셋에 그런 이름이
// 있을 수 있고, 복사한 것은 그대로 붙어야 한다.
Result<void> ReadName(const JsonValue& value, NamePool& names, Allocator& allocator,
                      Name& out) noexcept {
    if (!value.IsString()) {
        return Corrupt();
    }

    if (value.GetString().IsEmpty()) {
        out = Name();
        return Result<void>::Success();
    }

    if (!IsStorableName(allocator, value.GetString())) {
        return Corrupt();
    }

    const auto name = names.TryIntern(value.GetString());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out = name.Value();
    return Result<void>::Success();
}

Result<void> ReadCurve(const JsonValue& object, NamePool& names, SkeletonCurveInfo& out) noexcept {
    const JsonValue morph = object.Find("morph");
    const JsonValue material = object.Find("material");
    const JsonValue maxLod = object.Find("maxLod");
    const JsonValue bones = object.Find("bones");
    if (!morph.IsBool() || !material.IsBool() || !maxLod.IsNumber() || !bones.IsArray()) {
        return Corrupt();
    }

    const Result<int64> lod = maxLod.TryGetInt64();
    if (!lod || lod.Value() < 0 || lod.Value() > LastLod) {
        return Corrupt();
    }

    Allocator& allocator = out.linkedBones.GetAllocator();
    if (auto read = ReadName(object.Find("name"), names, allocator, out.name); !read) {
        return read;
    }

    if (out.name.IsNone()) {
        return Corrupt();
    }

    out.isMorphTarget = morph.GetBool();
    out.isMaterial = material.GetBool();
    out.maxLod = static_cast<uint8>(lod.Value());
    if (auto reserved = out.linkedBones.TryReserve(bones.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < bones.Size(); ++index) {
        Name bone;
        if (auto read = ReadName(bones.At(index), names, allocator, bone); !read) {
            return read;
        }

        (void)out.linkedBones.TryPushBack(bone);
    }

    return Result<void>::Success();
}

Result<void> ReadCurves(const JsonValue& root, NamePool& names,
                        Array<SkeletonCurveInfo>& out) noexcept {
    const JsonValue version = root.Find(MarkerKey);
    if (!version.IsNumber()) {
        return Corrupt();
    }

    if (const auto number = version.TryGetInt64(); !number || number.Value() != TextVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const JsonValue array = root.Find("curves");
    if (!array.IsArray()) {
        return Corrupt();
    }

    for (usize index = 0; index < array.Size(); ++index) {
        const JsonValue object = array.At(index);
        if (!object.IsObject()) {
            return Corrupt();
        }

        SkeletonCurveInfo curve(out.GetAllocator());
        if (auto read = ReadCurve(object, names, curve); !read) {
            return read;
        }

        if (auto added = out.TryPushBack(Move(curve)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace curve_info_clip_file

using namespace curve_info_clip_file;

Result<void> WriteCurveInfoText(Span<const SkeletonCurveInfo> curves, NamePool& names,
                                StringBuilderBase& out) noexcept {
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    (void)writer.BeginObject();
    (void)writer.Key(MarkerKey);
    (void)writer.Int64(TextVersion);
    (void)writer.Key("curves");
    (void)writer.BeginArray();
    for (const SkeletonCurveInfo& curve : curves) {
        if (auto written = WriteCurve(writer, curve, names); !written) {
            return written;
        }
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    return writer.Finish();
}

bool IsCurveInfoText(StringView text) noexcept {
    return ui::StartsWithJsonKey(text, MarkerKey);
}

Result<void> ReadCurveInfoText(StringView text, NamePool& names,
                               Array<SkeletonCurveInfo>& out) noexcept {
    out.Clear();
    JsonDocument document(out.GetAllocator());
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    if (!document.Root().IsObject()) {
        return Corrupt();
    }

    auto read = ReadCurves(document.Root(), names, out);
    if (!read) {
        out.Clear();
    }

    return read;
}

} // namespace rocks::editor
