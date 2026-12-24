#include <MeshTools/Collision/CollisionClip.h>

#include <Base/TypeTraits.h>
#include <Core/Math/Quaternion.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NumberText.h>

// 클립보드에 두는 충돌 글이다(Docs/Design/MeshEditor 16.4절 9). 종류마다 배열 하나이고 빈 종류는
// 쓰지 않는다.
//
//   {"rocksCollision":1,"spheres":[{"mass":true,"collision":3,"restOffset":0.0,
//    "center":[0.0,0.0,0.0],"radius":50.0}],"convexes":[...]}
namespace rocks {

namespace collision_text_file {

namespace {

constexpr StringView MarkerKey = "rocksCollision";
constexpr int64 TextVersion = 1;
constexpr StringView MarkerPrefix = "\"rocksCollision\"";
constexpr usize VectorSize = 3;
constexpr usize QuaternionSize = 4;

// ---- 쓰기 ----

template <usize Count>
Result<void> WriteNumbers(JsonWriter& writer, StringView key,
                          const double (&values)[Count]) noexcept {
    (void)writer.Key(key);
    (void)writer.BeginArray();
    for (const double value : values) {
        (void)writer.Double(value);
    }

    return writer.EndArray();
}

void WriteVector(JsonWriter& writer, StringView key, const Vec3d& value) noexcept {
    (void)WriteNumbers(writer, key, {value.x, value.y, value.z});
}

void WriteRotator(JsonWriter& writer, const Rotator<double>& value) noexcept {
    (void)WriteNumbers(writer, "rotation", {value.pitch, value.yaw, value.roll});
}

void WriteFloat(JsonWriter& writer, StringView key, float value) noexcept {
    (void)writer.Key(key);
    (void)writer.Float(value);
}

void WriteFields(JsonWriter& writer, const CollisionSphere& shape) noexcept {
    WriteVector(writer, "center", shape.center);
    WriteFloat(writer, "radius", shape.radius);
}

void WriteFields(JsonWriter& writer, const CollisionBox& shape) noexcept {
    WriteVector(writer, "center", shape.center);
    WriteRotator(writer, shape.rotation);
    WriteVector(writer, "size", shape.size);
}

void WriteFields(JsonWriter& writer, const CollisionCapsule& shape) noexcept {
    WriteVector(writer, "center", shape.center);
    WriteRotator(writer, shape.rotation);
    WriteFloat(writer, "radius", shape.radius);
    WriteFloat(writer, "length", shape.length);
}

void WriteFields(JsonWriter& writer, const CollisionTaperedCapsule& shape) noexcept {
    WriteVector(writer, "center", shape.center);
    WriteRotator(writer, shape.rotation);
    WriteFloat(writer, "radius0", shape.radius0);
    WriteFloat(writer, "radius1", shape.radius1);
    WriteFloat(writer, "length", shape.length);
}

void WriteFields(JsonWriter& writer, const CollisionCylinder& shape) noexcept {
    WriteVector(writer, "center", shape.center);
    WriteRotator(writer, shape.rotation);
    WriteFloat(writer, "radius", shape.radius);
    WriteFloat(writer, "length", shape.length);
}

void WriteFields(JsonWriter& writer, const CollisionConvex& shape) noexcept {
    WriteVector(writer, "translation", shape.transform.translation);
    const Quatd& rotation = shape.transform.rotation;
    (void)WriteNumbers(writer, "rotation", {rotation.x, rotation.y, rotation.z, rotation.w});
    WriteVector(writer, "scale", shape.transform.scale);
}

void WriteGeometry(JsonWriter& writer, const ConvexGeometry& geometry) noexcept {
    (void)writer.Key("vertices");
    (void)writer.BeginArray();
    for (const Vec3d& vertex : geometry.vertices) {
        (void)writer.Double(vertex.x);
        (void)writer.Double(vertex.y);
        (void)writer.Double(vertex.z);
    }

    (void)writer.EndArray();
    (void)writer.Key("indices");
    (void)writer.BeginArray();
    for (const uint32 index : geometry.indices) {
        (void)writer.UInt64(index);
    }

    (void)writer.EndArray();
}

// 형상 하나의 공통 값과 종류의 값을 쓴다. 쓰기 오류는 writer가 기억한다.
template <typename Shape>
Result<void> WriteShape(JsonWriter& writer, const Shape& shape, const ConvexGeometry* geometry,
                        NamePool& names) noexcept {
    (void)writer.BeginObject();
    if (!shape.name.IsNone()) {
        const auto name = names.Acquire(shape.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        (void)writer.Key("name");
        (void)writer.String(name.Value().View());
    }

    (void)writer.Key("mass");
    (void)writer.Bool(shape.contributeToMass);
    (void)writer.Key("collision");
    (void)writer.UInt64(static_cast<uint64>(shape.collisionEnabled));
    WriteFloat(writer, "restOffset", shape.restOffset);
    WriteFields(writer, shape);
    if (geometry != nullptr) {
        WriteGeometry(writer, *geometry);
    }

    return writer.EndObject();
}

template <typename Shape>
Result<void> WriteShapes(JsonWriter& writer, StringView key, const Array<Shape>& shapes,
                         Span<const ConvexGeometry> geometry, NamePool& names) noexcept {
    if (shapes.IsEmpty()) {
        return Result<void>::Success();
    }

    (void)writer.Key(key);
    (void)writer.BeginArray();
    for (usize index = 0; index < shapes.Size(); ++index) {
        const ConvexGeometry* convex = index < geometry.Size() ? &geometry[index] : nullptr;
        if (auto written = WriteShape(writer, shapes[index], convex, names); !written) {
            return written;
        }
    }

    return writer.EndArray();
}

// ---- 읽기 ----

// 값을 읽는다. 하나라도 없거나 종류가 다르면 거짓이고, 모르는 키는 보지 않는다.
bool ReadFloat(const JsonValue& object, StringView key, float& out) noexcept {
    const JsonValue value = object.Find(key);
    if (!value.IsNumber()) {
        return false;
    }

    // double을 거치면 두 번 반올림한다(JsonWriter::Float).
    const Result<float> read = TryParseFloat(value.RawNumber());
    if (read) {
        out = read.Value();
    }

    return read.IsOk();
}

template <usize Count>
bool ReadNumbers(const JsonValue& object, StringView key, double (&out)[Count]) noexcept {
    const JsonValue array = object.Find(key);
    if (!array.IsArray() || array.Size() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        const Result<double> read = array.At(index).TryGetDouble();
        if (!read) {
            return false;
        }

        out[index] = read.Value();
    }

    return true;
}

bool ReadVector(const JsonValue& object, StringView key, Vec3d& out) noexcept {
    double values[VectorSize] = {};
    const bool read = ReadNumbers(object, key, values);
    if (read) {
        out = Vec3d(values[0], values[1], values[2]);
    }

    return read;
}

bool ReadRotator(const JsonValue& object, Rotator<double>& out) noexcept {
    double values[VectorSize] = {};
    const bool read = ReadNumbers(object, "rotation", values);
    if (read) {
        out = Rotator<double>(values[0], values[1], values[2]);
    }

    return read;
}

bool ReadFields(const JsonValue& object, CollisionSphere& shape) noexcept {
    return ReadVector(object, "center", shape.center) && ReadFloat(object, "radius", shape.radius);
}

bool ReadFields(const JsonValue& object, CollisionBox& shape) noexcept {
    return ReadVector(object, "center", shape.center) && ReadRotator(object, shape.rotation) &&
           ReadVector(object, "size", shape.size);
}

bool ReadFields(const JsonValue& object, CollisionCapsule& shape) noexcept {
    return ReadVector(object, "center", shape.center) && ReadRotator(object, shape.rotation) &&
           ReadFloat(object, "radius", shape.radius) && ReadFloat(object, "length", shape.length);
}

bool ReadFields(const JsonValue& object, CollisionTaperedCapsule& shape) noexcept {
    return ReadVector(object, "center", shape.center) && ReadRotator(object, shape.rotation) &&
           ReadFloat(object, "radius0", shape.radius0) &&
           ReadFloat(object, "radius1", shape.radius1) && ReadFloat(object, "length", shape.length);
}

bool ReadFields(const JsonValue& object, CollisionCylinder& shape) noexcept {
    return ReadVector(object, "center", shape.center) && ReadRotator(object, shape.rotation) &&
           ReadFloat(object, "radius", shape.radius) && ReadFloat(object, "length", shape.length);
}

bool ReadFields(const JsonValue& object, CollisionConvex& shape) noexcept {
    double rotation[QuaternionSize] = {};
    if (!ReadVector(object, "translation", shape.transform.translation) ||
        !ReadNumbers(object, "rotation", rotation) ||
        !ReadVector(object, "scale", shape.transform.scale)) {
        return false;
    }

    shape.transform.rotation = Quatd(rotation[0], rotation[1], rotation[2], rotation[3]);
    return true;
}

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

Result<void> ReadGeometry(const JsonValue& object, ConvexGeometry& out) noexcept {
    const JsonValue vertices = object.Find("vertices");
    const JsonValue indices = object.Find("indices");
    if (!vertices.IsArray() || vertices.Size() % VectorSize != 0 || !indices.IsArray()) {
        return Corrupt();
    }

    if (auto reserved = out.vertices.TryReserve(vertices.Size() / VectorSize); !reserved) {
        return reserved;
    }

    if (auto reserved = out.indices.TryReserve(indices.Size()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < vertices.Size(); at += VectorSize) {
        const Result<double> x = vertices.At(at).TryGetDouble();
        const Result<double> y = vertices.At(at + 1).TryGetDouble();
        const Result<double> z = vertices.At(at + 2).TryGetDouble();
        if (!x || !y || !z) {
            return Corrupt();
        }

        (void)out.vertices.TryPushBack(Vec3d(x.Value(), y.Value(), z.Value()));
    }

    for (usize at = 0; at < indices.Size(); ++at) {
        const Result<uint64> index = indices.At(at).TryGetUInt64();
        if (!index || index.Value() >= out.vertices.Size()) {
            return Corrupt();
        }

        (void)out.indices.TryPushBack(static_cast<uint32>(index.Value()));
    }

    return ValidateConvexGeometry(out) ? Result<void>::Success() : Corrupt();
}

template <typename Shape>
Result<void> ReadShape(const JsonValue& object, NamePool& names, Shape& out) noexcept {
    const JsonValue mass = object.Find("mass");
    const JsonValue enabled = object.Find("collision");
    if (!mass.IsBool() || !enabled.IsNumber() || !ReadFloat(object, "restOffset", out.restOffset) ||
        !ReadFields(object, out)) {
        return Corrupt();
    }

    const Result<uint64> value = enabled.TryGetUInt64();
    if (!value || value.Value() >= CollisionEnabledCount) {
        return Corrupt();
    }

    out.contributeToMass = mass.GetBool();
    out.collisionEnabled = static_cast<CollisionEnabled>(value.Value());
    const JsonValue name = object.Find("name");
    if (!name.IsValid()) {
        return Result<void>::Success();
    }

    if (!name.IsString()) {
        return Corrupt();
    }

    auto interned = names.TryIntern(name.GetString());
    if (!interned) {
        return Result<void>::Failure(interned.Error());
    }

    out.name = interned.Value();
    return Result<void>::Success();
}

template <typename Shape>
Result<void> ReadShapes(const JsonValue& root, StringView key, NamePool& names, Array<Shape>& out,
                        Array<ConvexGeometry>& convexes) noexcept {
    const JsonValue array = root.Find(key);
    if (!array.IsValid()) {
        return Result<void>::Success();
    }

    if (!array.IsArray() || array.Size() > CollisionMaxElements) {
        return Corrupt();
    }

    if (auto reserved = out.TryReserve(array.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < array.Size(); ++index) {
        const JsonValue object = array.At(index);
        if (!object.IsObject()) {
            return Corrupt();
        }

        Shape shape;
        if (auto read = ReadShape(object, names, shape); !read) {
            return read;
        }

        (void)out.TryPushBack(shape);
        if constexpr (IsSameV<Shape, CollisionConvex>) {
            ConvexGeometry geometry(convexes.GetAllocator());
            if (auto read = ReadGeometry(object, geometry); !read) {
                return read;
            }

            if (auto pushed = convexes.TryPushBack(Move(geometry)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ReadClip(const JsonValue& root, NamePool& names, CollisionClip& out) noexcept {
    const JsonValue version = root.Find(MarkerKey);
    if (!version.IsNumber()) {
        return Corrupt();
    }

    if (const auto number = version.TryGetInt64(); !number || number.Value() != TextVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    SimpleCollision& shapes = out.shapes;
    Result<void> read = ReadShapes(root, "spheres", names, shapes.spheres, out.convexes);
    if (read) {
        read = ReadShapes(root, "boxes", names, shapes.boxes, out.convexes);
    }

    if (read) {
        read = ReadShapes(root, "capsules", names, shapes.capsules, out.convexes);
    }

    if (read) {
        read = ReadShapes(root, "taperedCapsules", names, shapes.taperedCapsules, out.convexes);
    }

    if (read) {
        read = ReadShapes(root, "cylinders", names, shapes.cylinders, out.convexes);
    }

    if (read) {
        read = ReadShapes(root, "convexes", names, shapes.convexes, out.convexes);
    }

    if (read && !ValidateSimpleCollision(shapes)) {
        read = Corrupt();
    }

    return read;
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

} // namespace collision_text_file

using namespace collision_text_file;

Result<void> WriteCollisionText(const CollisionClip& clip, NamePool& names,
                                StringBuilderBase& out) noexcept {
    const SimpleCollision& shapes = clip.shapes;
    if (shapes.convexes.Size() != clip.convexes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    (void)writer.BeginObject();
    (void)writer.Key(MarkerKey);
    Result<void> written = writer.Int64(TextVersion);
    if (written) {
        written = WriteShapes(writer, "spheres", shapes.spheres, {}, names);
    }

    if (written) {
        written = WriteShapes(writer, "boxes", shapes.boxes, {}, names);
    }

    if (written) {
        written = WriteShapes(writer, "capsules", shapes.capsules, {}, names);
    }

    if (written) {
        written = WriteShapes(writer, "taperedCapsules", shapes.taperedCapsules, {}, names);
    }

    if (written) {
        written = WriteShapes(writer, "cylinders", shapes.cylinders, {}, names);
    }

    if (written) {
        written = WriteShapes(writer, "convexes", shapes.convexes, clip.convexes.View(), names);
    }

    if (!written) {
        return written;
    }

    (void)writer.EndObject();
    return writer.Finish();
}

bool IsCollisionText(StringView text) noexcept {
    text = SkipSpace(text);
    if (text.IsEmpty() || text.Data()[0] != '{') {
        return false;
    }

    text = SkipSpace(text.SliceBytes(1, text.ByteCount() - 1));
    return text.ByteCount() >= MarkerPrefix.ByteCount() &&
           text.SliceBytes(0, MarkerPrefix.ByteCount()) == MarkerPrefix;
}

Result<void> ReadCollisionText(StringView text, NamePool& names, CollisionClip& out) noexcept {
    Allocator& allocator = out.convexes.GetAllocator();
    CollisionClip clip(allocator);
    out = CollisionClip(allocator);
    JsonDocument document(allocator);
    if (const JsonError error = document.Parse(text); !error.Succeeded()) {
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    if (!document.Root().IsObject()) {
        return Corrupt();
    }

    if (auto read = ReadClip(document.Root(), names, clip); !read) {
        return read;
    }

    out = Move(clip);
    return Result<void>::Success();
}

} // namespace rocks
