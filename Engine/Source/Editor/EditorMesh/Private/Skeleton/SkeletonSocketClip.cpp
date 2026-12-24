#include "SkeletonSocketClip.h"

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>

// {"rocksBoneSockets":1,"sockets":[{"skeleton":true,"name":"Grip","bone":"hand",
//   "location":[0.0,0.0,0.0],"rotation":[0.0,0.0,0.0],"scale":[1.0,1.0,1.0],
//   "alwaysAnimated":true}]}
namespace rocks::editor {

namespace skeleton_socket_clip_file {

namespace {

constexpr StringView MarkerKey = "rocksBoneSockets";
constexpr StringView MarkerPrefix = "\"rocksBoneSockets\"";
constexpr int64 TextVersion = 1;
constexpr usize AxisCount = 3;

// 쓰기 오류는 writer가 기억하고 Finish가 준다.
void WriteNumbers(JsonWriter& writer, StringView key, const double (&values)[AxisCount]) noexcept {
    (void)writer.Key(key);
    (void)writer.BeginArray();
    for (const double value : values) {
        (void)writer.Double(value);
    }

    (void)writer.EndArray();
}

Result<void> WriteName(JsonWriter& writer, StringView key, Name name, NamePool& names) noexcept {
    const auto text = names.Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    (void)writer.Key(key);
    return writer.String(text.Value().View());
}

Result<void> WriteSocket(JsonWriter& writer, const SkeletonSocketClipEntry& entry,
                         NamePool& names) noexcept {
    const BoneSocket& socket = entry.socket;
    (void)writer.BeginObject();
    (void)writer.Key("skeleton");
    (void)writer.Bool(entry.onSkeleton);
    if (auto written = WriteName(writer, "name", socket.name, names); !written) {
        return written;
    }

    if (auto written = WriteName(writer, "bone", socket.boneName, names); !written) {
        return written;
    }

    const Vec3d& location = socket.relativeLocation;
    const Rotator<double>& rotation = socket.relativeRotation;
    const Vec3d& scale = socket.relativeScale;
    WriteNumbers(writer, "location", {location.x, location.y, location.z});
    WriteNumbers(writer, "rotation", {rotation.pitch, rotation.yaw, rotation.roll});
    WriteNumbers(writer, "scale", {scale.x, scale.y, scale.z});
    (void)writer.Key("alwaysAnimated");
    (void)writer.Bool(socket.forceAlwaysAnimated);
    return writer.EndObject();
}

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

bool ReadNumbers(const JsonValue& object, StringView key, double (&out)[AxisCount]) noexcept {
    const JsonValue array = object.Find(key);
    if (!array.IsArray() || array.Size() != AxisCount) {
        return false;
    }

    for (usize axis = 0; axis < AxisCount; ++axis) {
        const Result<double> read = array.At(axis).TryGetDouble();
        if (!read) {
            return false;
        }

        out[axis] = read.Value();
    }

    return true;
}

// 빈 이름과 "None", 앞뒤에 빈칸이 있는 이름은 소켓이나 본의 이름이 될 수 없다.
Result<void> ReadName(const JsonValue& object, StringView key, NamePool& names,
                      Name& out) noexcept {
    const JsonValue value = object.Find(key);
    if (!value.IsString() || value.GetString().IsEmpty() ||
        value.GetString().TrimAscii() != value.GetString()) {
        return Corrupt();
    }

    const auto name = names.TryIntern(value.GetString());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out = name.Value();
    return out.IsNone() ? Corrupt() : Result<void>::Success();
}

Result<void> ReadSocket(const JsonValue& object, NamePool& names,
                        SkeletonSocketClipEntry& out) noexcept {
    const JsonValue skeleton = object.Find("skeleton");
    const JsonValue animated = object.Find("alwaysAnimated");
    double location[AxisCount] = {};
    double rotation[AxisCount] = {};
    double scale[AxisCount] = {};
    if (!skeleton.IsBool() || !animated.IsBool() || !ReadNumbers(object, "location", location) ||
        !ReadNumbers(object, "rotation", rotation) || !ReadNumbers(object, "scale", scale)) {
        return Corrupt();
    }

    out.onSkeleton = skeleton.GetBool();
    out.socket.forceAlwaysAnimated = animated.GetBool();
    out.socket.relativeLocation = Vec3d(location[0], location[1], location[2]);
    out.socket.relativeRotation = Rotator<double>(rotation[0], rotation[1], rotation[2]);
    out.socket.relativeScale = Vec3d(scale[0], scale[1], scale[2]);
    if (auto read = ReadName(object, "name", names, out.socket.name); !read) {
        return read;
    }

    return ReadName(object, "bone", names, out.socket.boneName);
}

Result<void> ReadSockets(const JsonValue& root, NamePool& names,
                         Array<SkeletonSocketClipEntry>& out) noexcept {
    const JsonValue version = root.Find(MarkerKey);
    if (!version.IsNumber()) {
        return Corrupt();
    }

    if (const auto number = version.TryGetInt64(); !number || number.Value() != TextVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const JsonValue array = root.Find("sockets");
    if (!array.IsArray()) {
        return Corrupt();
    }

    if (auto reserved = out.TryReserve(array.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < array.Size(); ++index) {
        const JsonValue object = array.At(index);
        SkeletonSocketClipEntry entry;
        if (!object.IsObject()) {
            return Corrupt();
        }

        if (auto read = ReadSocket(object, names, entry); !read) {
            return read;
        }

        (void)out.TryPushBack(entry);
    }

    return Result<void>::Success();
}

bool IsJsonSpace(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

StringView SkipSpace(StringView text) noexcept {
    usize at = 0;
    while (at < text.ByteCount() && IsJsonSpace(text.Data()[at])) {
        ++at;
    }

    return text.SliceBytes(at, text.ByteCount() - at);
}

} // namespace

} // namespace skeleton_socket_clip_file

using namespace skeleton_socket_clip_file;

Result<void> WriteSkeletonSocketText(Span<const SkeletonSocketClipEntry> sockets, NamePool& names,
                                     StringBuilderBase& out) noexcept {
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    (void)writer.BeginObject();
    (void)writer.Key(MarkerKey);
    (void)writer.Int64(TextVersion);
    (void)writer.Key("sockets");
    (void)writer.BeginArray();
    for (const SkeletonSocketClipEntry& entry : sockets) {
        if (auto written = WriteSocket(writer, entry, names); !written) {
            return written;
        }
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    return writer.Finish();
}

bool IsSkeletonSocketText(StringView text) noexcept {
    text = SkipSpace(text);
    if (text.IsEmpty() || text.Data()[0] != '{') {
        return false;
    }

    text = SkipSpace(text.SliceBytes(1, text.ByteCount() - 1));
    return text.ByteCount() >= MarkerPrefix.ByteCount() &&
           text.SliceBytes(0, MarkerPrefix.ByteCount()) == MarkerPrefix;
}

Result<void> ReadSkeletonSocketText(StringView text, NamePool& names,
                                    Array<SkeletonSocketClipEntry>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    JsonDocument document(allocator);
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    if (!document.Root().IsObject()) {
        return Corrupt();
    }

    auto read = ReadSockets(document.Root(), names, out);
    if (!read) {
        out.Clear();
    }

    return read;
}

} // namespace rocks::editor
