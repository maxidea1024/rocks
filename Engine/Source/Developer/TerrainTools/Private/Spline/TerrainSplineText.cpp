// 복사한 spline의 글(Docs/Design/Terrain 8.12.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextJson.h>
#include <ReflectionText/TextReference.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineText.h>

namespace rocks {

namespace {

// 키가 늘거나 뜻이 바뀌면 올린다. 1에는 메시와 socket, 점의 칠과 높이 옵션이 없었다. 1의 키는
// 뜻이 그대로라 함께 읽는다.
constexpr uint64 SplineTextVersion = 2;
constexpr uint64 SplineTextFirstVersion = 1;
constexpr StringView SplineTextKey = "terrainSplines";
constexpr StringView SplineTextQuotedKey = "\"terrainSplines\"";
constexpr StringView SplineTextPoints = "points";
constexpr StringView SplineTextSegments = "segments";
constexpr StringView SplineTextLocation = "location";
constexpr StringView SplineTextRotation = "rotation";
constexpr StringView SplineTextStart = "start";
constexpr StringView SplineTextEnd = "end";
constexpr StringView SplineTextLayer = "layerName";
constexpr StringView SplineTextMeshScale = "meshScale";
constexpr StringView SplineTextMesh = "mesh";
constexpr StringView SplineTextMaterials = "materialOverrides";
constexpr StringView SplineTextRendering = "rendering";
constexpr StringView SplineTextStartSocket = "startSocket";
constexpr StringView SplineTextEndSocket = "endSocket";
constexpr StringView SplineTextSocketName = "name";
constexpr StringView SplineTextSeed = "randomSeed";
constexpr StringView SplineTextMeshes = "meshes";
// 에셋 id와 객체 경로를 나누는 글자다(AssetTextResolver와 같다).
constexpr char SplineTextPathSeparator = '.';
constexpr usize SplineTextAxes = 3;

template <typename Values>
struct SplineTextFloat {
    StringView key;
    float Values::* field;
};

template <typename Values>
struct SplineTextFlag {
    StringView key;
    bool Values::* field;
};

constexpr SplineTextFloat<TerrainSplinePointValues> SplineTextPointFloats[] = {
    {"width", &TerrainSplinePointValues::width},
    {"layerWidthRatio", &TerrainSplinePointValues::layerWidthRatio},
    {"sideFalloff", &TerrainSplinePointValues::sideFalloff},
    {"leftSideFalloffFactor", &TerrainSplinePointValues::leftSideFalloffFactor},
    {"rightSideFalloffFactor", &TerrainSplinePointValues::rightSideFalloffFactor},
    {"leftSideLayerFalloffFactor", &TerrainSplinePointValues::leftSideLayerFalloffFactor},
    {"rightSideLayerFalloffFactor", &TerrainSplinePointValues::rightSideLayerFalloffFactor},
    {"endFalloff", &TerrainSplinePointValues::endFalloff},
    {"meshOffset", &TerrainSplinePointValues::meshOffset}};

constexpr SplineTextFlag<TerrainSplinePointValues> SplineTextPointFlags[] = {
    {"raisesTerrain", &TerrainSplinePointValues::raisesTerrain},
    {"lowersTerrain", &TerrainSplinePointValues::lowersTerrain}};

constexpr SplineTextFloat<TerrainSplineSegmentValues> SplineTextSegmentFloats[] = {
    {"startTangentLength", &TerrainSplineSegmentValues::startTangentLength},
    {"endTangentLength", &TerrainSplineSegmentValues::endTangentLength}};

constexpr SplineTextFlag<TerrainSplineSegmentValues> SplineTextSegmentFlags[] = {
    {"raisesTerrain", &TerrainSplineSegmentValues::raisesTerrain},
    {"lowersTerrain", &TerrainSplineSegmentValues::lowersTerrain}};

// --- 에셋 참조. `<AssetId 36자>[.<객체 경로>]`이고 null은 JSON null이다.

Result<void> AppendSplineAsset(AssetId asset, StringView path, StringBuilderBase& out) noexcept {
    auto added = out.TryAppendFormat("{}", asset);
    if (!added || path.IsEmpty()) {
        return added;
    }

    return out.TryAppendFormat(".{}", path);
}

Result<AssetId> ParseSplineAsset(StringView text, StringView& path) noexcept {
    usize end = 0;
    while (end < text.ByteCount() && text.Data()[end] != SplineTextPathSeparator) {
        ++end;
    }

    path = end < text.ByteCount() ? text.SliceBytes(end + 1, text.ByteCount() - end - 1)
                                  : StringView();
    const bool hasEmptyPath = end < text.ByteCount() && path.IsEmpty();
    auto asset = AssetId::TryParse(text.SliceBytes(0, end));
    if (!asset || asset.Value().IsNull() || hasEmptyPath) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    return asset;
}

// 리플렉션 struct 안의 에셋 참조를 같은 글로 읽고 쓴다. 에셋을 열지 않고 있는지도 보지 않는다.
class SplineTextReferences final : public reflection_text::TextReferenceResolver {
public:
    Result<void> Resolve(StringView text, TypeId, reflection_text::TextReferenceKind kind,
                         FieldValue& out) noexcept override {
        if (kind != reflection_text::TextReferenceKind::Soft) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        StringView path;
        const auto asset = ParseSplineAsset(text, path);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        out.guid = asset.Value().value;
        return out.string.TryAssign(path);
    }

    Result<void> Format(reflection_text::TextReferenceKind kind, const FieldValue& value,
                        StringBuilderBase& out) noexcept override {
        if (kind != reflection_text::TextReferenceKind::Soft) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        return AppendSplineAsset(AssetId{value.guid}, value.string.View(), out);
    }
};

// 리플렉션 struct를 JSON 객체로 쓰고 읽는 데 드는 것이다.
class SplineTextStructs final {
public:
    SplineTextStructs(ObjectRegistry& objects, const ObjectAccessContext& access) noexcept
        : objects_(objects), access_(access) {
        options_.resolver = &references_;
        options_.names = objects.Names();
    }

    SplineTextStructs(const SplineTextStructs&) = delete;
    SplineTextStructs& operator=(const SplineTextStructs&) = delete;

    // Write와 Read가 먼저 있는지 본다.
    NamePool& Names() const noexcept {
        return *objects_.Names();
    }

    template <class T>
    Result<void> Write(JsonWriter& writer, const T& value) const noexcept {
        const auto type = objects_.Types().AcquireStructByNative(NativeTypeKey<T>());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        // 쓰기는 값을 읽기만 한다.
        return reflection_text::ExportJson(
            reflection_text::AssignmentTarget::Value(objects_, access_, type.Value(),
                                                     const_cast<T*>(&value), TerrainAllocator()),
            writer, options_);
    }

    // 없는 키는 out의 지금 값이다. 오류: 형식이 다르거나 모르는 키 CorruptData(첫 까닭은 로그에
    // 남긴다). 실수는 유한하지 않은 값도 받으므로 부르는 쪽이 값을 검사한다.
    template <class T>
    Result<void> Read(JsonValue value, T& out) const noexcept {
        if (!value.IsObject()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const auto type = objects_.Types().AcquireStructByNative(NativeTypeKey<T>());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        reflection_text::TextDiagnostics diagnostics(TerrainAllocator());
        auto prepared = reflection_text::ImportJson(
            value,
            reflection_text::AssignmentTarget::Value(objects_, access_, type.Value(), &out,
                                                     TerrainAllocator()),
            options_, diagnostics);
        Result<void> read = Result<void>::Success();
        if (!prepared) {
            read = Result<void>::Failure(prepared.Error());
        } else if (auto published = prepared.Value().Publish(); !published) {
            read = Result<void>::Failure(published.Error());
        }

        if (diagnostics.Count() != 0) {
            const reflection_text::TextDiagnostic first = diagnostics.Get(0);
            Log::Warning(
                LogTerrainTools,
                "The mesh values of the copied terrain splines are not valid: {Problem} at "
                "\"{Path}\": {Message}",
                reflection_text::TextDiagnosticCodeName(first.code), first.path, first.message);
        }

        const bool isCorrupt = !read && (read.Error() == ErrorCode::InvalidArgument ||
                                         read.Error() == ErrorCode::CapacityExceeded);
        return isCorrupt ? Result<void>::Failure(ErrorCode::CorruptData) : Move(read);
    }

private:
    ObjectRegistry& objects_;
    ObjectAccessContext access_;
    SplineTextReferences references_;
    reflection_text::TextCodecOptions options_;
};

// --- 쓰기. 중간의 실패는 writer가 기억해 Finish가 준다.

void WriteSplineAxes(JsonWriter& writer, StringView key, double x, double y, double z) noexcept {
    (void)writer.Key(key);
    (void)writer.BeginArray();
    (void)writer.Double(x);
    (void)writer.Double(y);
    (void)writer.Double(z);
    (void)writer.EndArray();
}

template <typename Values, usize FloatCount, usize FlagCount>
void WriteSplineNumbers(JsonWriter& writer, const Values& values,
                        const SplineTextFloat<Values> (&numbers)[FloatCount],
                        const SplineTextFlag<Values> (&flags)[FlagCount]) noexcept {
    for (const SplineTextFloat<Values>& number : numbers) {
        (void)writer.Key(number.key);
        (void)writer.Float(values.*number.field);
    }

    for (const SplineTextFlag<Values>& flag : flags) {
        (void)writer.Key(flag.key);
        (void)writer.Bool(values.*flag.field);
    }
}

Result<void> WriteSplineName(JsonWriter& writer, StringView key, Name name,
                             NamePool& names) noexcept {
    auto text = names.Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    (void)writer.Key(key);
    return writer.String(text.Value().View());
}

template <class T>
Result<void> WriteSplineAsset(JsonWriter& writer, const SoftObjectRef<T>& asset) noexcept {
    if (asset.IsNull()) {
        return writer.Null();
    }

    StringBuilder<> text(TerrainAllocator());
    auto added = AppendSplineAsset(asset.asset, asset.objectPath.View(), text);
    return added ? writer.String(text.View()) : Move(added);
}

// 메시가 없고 설정이 기본값이면 부르지 않는다.
Result<void> WriteSplinePointMesh(JsonWriter& writer, const TerrainSplinePointMesh& mesh,
                                  const SplineTextStructs& structs) noexcept {
    (void)writer.Key(SplineTextMesh);
    if (auto written = WriteSplineAsset(writer, mesh.mesh); !written) {
        return written;
    }

    (void)writer.Key(SplineTextMaterials);
    (void)writer.BeginArray();
    for (const SoftObjectRef<MaterialBase>& material : mesh.materialOverrides) {
        if (auto written = WriteSplineAsset(writer, material); !written) {
            return written;
        }
    }

    (void)writer.EndArray();
    (void)writer.Key(SplineTextRendering);
    return structs.Write(writer, mesh.rendering);
}

Result<void> WriteSplineSegmentMeshes(JsonWriter& writer, const TerrainSplineSegmentMeshes& meshes,
                                      const SplineTextStructs& structs) noexcept {
    (void)writer.Key(SplineTextMeshes);
    (void)writer.BeginArray();
    for (const TerrainSplineSegmentMesh& mesh : meshes.meshes) {
        if (auto written = structs.Write(writer, mesh); !written) {
            return written;
        }
    }

    (void)writer.EndArray();
    (void)writer.Key(SplineTextRendering);
    return structs.Write(writer, meshes.rendering);
}

Result<void> WriteSplineSocket(JsonWriter& writer, StringView key,
                               const TerrainSplineSocket& socket, NamePool& names) noexcept {
    if (socket.name.IsNone()) {
        return Result<void>::Success();
    }

    (void)writer.Key(key);
    (void)writer.BeginObject();
    if (auto written = WriteSplineName(writer, SplineTextSocketName, socket.name, names);
        !written) {
        return written;
    }

    WriteSplineAxes(writer, SplineTextLocation, socket.location.x, socket.location.y,
                    socket.location.z);
    WriteSplineAxes(writer, SplineTextRotation, socket.rotation.pitch, socket.rotation.yaw,
                    socket.rotation.roll);
    return writer.EndObject();
}

Result<void> WriteSplineTextPoint(JsonWriter& writer, const TerrainSplinePointValues& point,
                                  const SplineTextStructs& structs) noexcept {
    (void)writer.BeginObject();
    WriteSplineAxes(writer, SplineTextLocation, point.location.x, point.location.y,
                    point.location.z);
    WriteSplineAxes(writer, SplineTextRotation, point.rotation.pitch, point.rotation.yaw,
                    point.rotation.roll);
    WriteSplineNumbers(writer, point, SplineTextPointFloats, SplineTextPointFlags);
    WriteSplineAxes(writer, SplineTextMeshScale, point.meshScale.x, point.meshScale.y,
                    point.meshScale.z);
    if (!point.layerName.IsNone()) {
        if (auto written =
                WriteSplineName(writer, SplineTextLayer, point.layerName, structs.Names());
            !written) {
            return written;
        }
    }

    if (!(point.mesh == TerrainSplineShared<TerrainSplinePointMesh>())) {
        if (auto written = WriteSplinePointMesh(writer, *point.mesh, structs); !written) {
            return written;
        }
    }

    return writer.EndObject();
}

Result<void> WriteSplineTextSegment(JsonWriter& writer, const TerrainSplineSegmentValues& segment,
                                    const SplineTextStructs& structs) noexcept {
    NamePool& names = structs.Names();
    (void)writer.BeginObject();
    (void)writer.Key(SplineTextStart);
    (void)writer.UInt64(segment.startPoint);
    (void)writer.Key(SplineTextEnd);
    (void)writer.UInt64(segment.endPoint);
    WriteSplineNumbers(writer, segment, SplineTextSegmentFloats, SplineTextSegmentFlags);
    if (!segment.layerName.IsNone()) {
        if (auto written = WriteSplineName(writer, SplineTextLayer, segment.layerName, names);
            !written) {
            return written;
        }
    }

    if (auto written = WriteSplineSocket(writer, SplineTextStartSocket, segment.startSocket, names);
        !written) {
        return written;
    }

    if (auto written = WriteSplineSocket(writer, SplineTextEndSocket, segment.endSocket, names);
        !written) {
        return written;
    }

    (void)writer.Key(SplineTextSeed);
    (void)writer.Int64(segment.randomSeed);
    if (!(segment.meshes == TerrainSplineShared<TerrainSplineSegmentMeshes>())) {
        if (auto written = WriteSplineSegmentMeshes(writer, *segment.meshes, structs); !written) {
            return written;
        }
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

// key가 flags의 것이면 값을 읽고 참이다.
template <typename Values, usize Count>
Result<bool> ReadSplineFlag(StringView key, JsonValue value,
                            const SplineTextFlag<Values> (&flags)[Count], Values& out) noexcept {
    for (const SplineTextFlag<Values>& flag : flags) {
        if (key != flag.key) {
            continue;
        }

        if (!value.IsBool()) {
            return Result<bool>::Failure(ErrorCode::CorruptData);
        }

        out.*flag.field = value.GetBool();
        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

// numbers와 flags 어느 것의 key도 아니면 CorruptData다.
template <typename Values, usize FloatCount, usize FlagCount>
Result<void> ReadSplineNumber(StringView key, JsonValue value,
                              const SplineTextFloat<Values> (&numbers)[FloatCount],
                              const SplineTextFlag<Values> (&flags)[FlagCount],
                              Values& out) noexcept {
    auto read = ReadSplineFloat(key, value, numbers, out);
    if (read && !read.Value()) {
        read = ReadSplineFlag(key, value, flags, out);
    }

    return read && read.Value() ? Result<void>::Success() : CorruptSplineText();
}

Result<void> ReadSplineName(JsonValue value, NamePool& names, Name& out) noexcept {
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

template <class T>
Result<void> ReadSplineAsset(JsonValue value, SoftObjectRef<T>& out) noexcept {
    if (value.IsNull()) {
        return out.TryAssign(AssetId{}, StringView());
    }

    if (!value.IsString()) {
        return CorruptSplineText();
    }

    StringView path;
    const auto asset = ParseSplineAsset(value.GetString(), path);
    if (!asset) {
        return CorruptSplineText();
    }

    auto assigned = out.TryAssign(asset.Value(), path);
    return assigned || assigned.Error() == ErrorCode::OutOfMemory ? Move(assigned)
                                                                  : CorruptSplineText();
}

Result<void> ReadSplineMaterials(JsonValue value,
                                 Array<SoftObjectRef<MaterialBase>>& out) noexcept {
    if (!value.IsArray()) {
        return CorruptSplineText();
    }

    out.Clear();
    for (usize index = 0; index < value.Size(); ++index) {
        SoftObjectRef<MaterialBase> material(TerrainAllocator());
        auto read = ReadSplineAsset(value.At(index), material);
        if (read) {
            read = out.TryPushBack(Move(material));
        }

        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadSplineRendering(JsonValue value, const SplineTextStructs& structs,
                                 TerrainSplineMeshSettings& out) noexcept {
    auto read = structs.Read(value, out);
    return read && !out.IsValid() ? CorruptSplineText() : Move(read);
}

Result<void> ReadSplineMeshes(JsonValue value, const SplineTextStructs& structs,
                              Array<TerrainSplineSegmentMesh>& out) noexcept {
    if (!value.IsArray()) {
        return CorruptSplineText();
    }

    out.Clear();
    for (usize index = 0; index < value.Size(); ++index) {
        TerrainSplineSegmentMesh mesh(TerrainAllocator());
        auto read = structs.Read(value.At(index), mesh);
        if (read && !mesh.IsFinite()) {
            read = CorruptSplineText();
        }

        if (read) {
            read = out.TryPushBack(Move(mesh));
        }

        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 이름이 없는 socket은 없는 것과 같다.
Result<void> ReadSplineSocket(JsonValue value, NamePool& names, TerrainSplineSocket& out) noexcept {
    if (!value.IsObject()) {
        return CorruptSplineText();
    }

    TerrainSplineSocket socket;
    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const JsonValue member = value.ValueAt(index);
        Result<void> read = CorruptSplineText();
        if (key == SplineTextSocketName) {
            read = ReadSplineName(member, names, socket.name);
        } else if (key == SplineTextLocation) {
            read = ReadSplineAxes(member, socket.location.x, socket.location.y, socket.location.z);
        } else if (key == SplineTextRotation) {
            read = ReadSplineAxes(member, socket.rotation.pitch, socket.rotation.yaw,
                                  socket.rotation.roll);
        }

        if (!read) {
            return read;
        }
    }

    out = socket.name.IsNone() ? TerrainSplineSocket() : socket;
    return Result<void>::Success();
}

// value를 나눠 쥐는 값으로 바꾼다.
template <class T>
Result<void> ShareSplineMesh(T&& value, TerrainSplineShared<T>& out) noexcept {
    auto shared = TerrainSplineShared<T>::Make(Move(value));
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    out = Move(shared.Value());
    return Result<void>::Success();
}

Result<void> ReadSplinePoint(JsonValue value, const SplineTextStructs& structs,
                             TerrainSplinePointValues& out) noexcept {
    if (!value.IsObject()) {
        return CorruptSplineText();
    }

    TerrainSplinePointMesh mesh;
    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const JsonValue member = value.ValueAt(index);
        Result<void> read = Result<void>::Success();
        if (key == SplineTextLocation) {
            read = ReadSplineAxes(member, out.location.x, out.location.y, out.location.z);
        } else if (key == SplineTextRotation) {
            read = ReadSplineAxes(member, out.rotation.pitch, out.rotation.yaw, out.rotation.roll);
        } else if (key == SplineTextMeshScale) {
            read = ReadSplineAxes(member, out.meshScale.x, out.meshScale.y, out.meshScale.z);
        } else if (key == SplineTextLayer) {
            read = ReadSplineName(member, structs.Names(), out.layerName);
        } else if (key == SplineTextMesh) {
            read = ReadSplineAsset(member, mesh.mesh);
        } else if (key == SplineTextMaterials) {
            read = ReadSplineMaterials(member, mesh.materialOverrides);
        } else if (key == SplineTextRendering) {
            read = ReadSplineRendering(member, structs, mesh.rendering);
        } else {
            read = ReadSplineNumber(key, member, SplineTextPointFloats, SplineTextPointFlags, out);
        }

        if (!read) {
            return read;
        }
    }

    if (auto shared = ShareSplineMesh(Move(mesh), out.mesh); !shared) {
        return shared;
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

Result<void> ReadSplineSeed(JsonValue value, int32& out) noexcept {
    const auto number =
        value.IsNumber() ? value.TryGetInt64() : Result<int64>::Failure(ErrorCode::CorruptData);
    if (!number || number.Value() < NumericLimits<int32>::Min() ||
        number.Value() > NumericLimits<int32>::Max()) {
        return CorruptSplineText();
    }

    out = static_cast<int32>(number.Value());
    return Result<void>::Success();
}

Result<void> ReadSplineSegment(JsonValue value, const SplineTextStructs& structs,
                               TerrainSplineSegmentValues& out) noexcept {
    if (!value.IsObject()) {
        return CorruptSplineText();
    }

    NamePool& names = structs.Names();
    TerrainSplineSegmentMeshes meshes;

    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const JsonValue member = value.ValueAt(index);
        Result<void> read = Result<void>::Success();
        if (key == SplineTextStart) {
            read = ReadSplineEnd(member, out.startPoint);
        } else if (key == SplineTextEnd) {
            read = ReadSplineEnd(member, out.endPoint);
        } else if (key == SplineTextLayer) {
            read = ReadSplineName(member, names, out.layerName);
        } else if (key == SplineTextStartSocket) {
            read = ReadSplineSocket(member, names, out.startSocket);
        } else if (key == SplineTextEndSocket) {
            read = ReadSplineSocket(member, names, out.endSocket);
        } else if (key == SplineTextSeed) {
            read = ReadSplineSeed(member, out.randomSeed);
        } else if (key == SplineTextMeshes) {
            read = ReadSplineMeshes(member, structs, meshes.meshes);
        } else if (key == SplineTextRendering) {
            read = ReadSplineRendering(member, structs, meshes.rendering);
        } else {
            read =
                ReadSplineNumber(key, member, SplineTextSegmentFloats, SplineTextSegmentFlags, out);
        }

        if (!read) {
            return read;
        }
    }

    if (auto shared = ShareSplineMesh(Move(meshes), out.meshes); !shared) {
        return shared;
    }

    return out.IsFinite() ? Result<void>::Success() : CorruptSplineText();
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
    if (!number || number.Value() < SplineTextFirstVersion || number.Value() > SplineTextVersion) {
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
                                        ObjectRegistry& objects,
                                        const ObjectAccessContext& access) noexcept {
    if (!CanWriteSplines(network)) {
        return Result<String>::Failure(ErrorCode::InvalidArgument);
    }

    if (objects.Names() == nullptr) {
        return Result<String>::Failure(ErrorCode::Unsupported);
    }

    if (network.points.Size() + network.segments.Size() > MaxObjects) {
        return Result<String>::Failure(ErrorCode::CapacityExceeded);
    }

    const SplineTextStructs structs(objects, access);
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
        if (auto written = WriteSplineTextPoint(writer, point, structs); !written) {
            return Result<String>::Failure(written.Error());
        }
    }

    (void)writer.EndArray();
    (void)writer.Key(SplineTextSegments);
    (void)writer.BeginArray();
    for (const TerrainSplineSegmentValues& segment : network.segments) {
        if (auto written = WriteSplineTextSegment(writer, segment, structs); !written) {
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

Result<TerrainSplineNetwork> TerrainSplineText::Read(StringView text, ObjectRegistry& objects,
                                                     const ObjectAccessContext& access,
                                                     usize& droppedSegments) noexcept {
    using ReadResult = Result<TerrainSplineNetwork>;
    droppedSegments = 0;
    if (objects.Names() == nullptr) {
        return ReadResult::Failure(ErrorCode::Unsupported);
    }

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

    const SplineTextStructs structs(objects, access);
    TerrainSplineNetwork network;
    for (usize index = 0; index < pointCount; ++index) {
        TerrainSplinePointValues point;
        auto read = ReadSplinePoint(points.At(index), structs, point);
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
        if (auto read = ReadSplineSegment(segments.At(index), structs, segment); !read) {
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
