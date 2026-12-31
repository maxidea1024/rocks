#include <MeshTools/Import/BasicShapeImporter.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/Import/BasicShapeMesh.h>
#include <MeshTools/StaticMeshImport.h>

// 기본 도형 원본 임포터다(Docs/Design/RocksStrata 36.3절 24 STD227).
namespace rocks {

namespace {

constexpr LogCategory LogBasicShapeImport{"BasicShapeImport"};
constexpr Guid BasicShapeImporterId{0x3b7c5e21a94d4f68ull, 0x8e02d6b1c47a95f3ull};
constexpr StringView BasicShapeExtensions[] = {"rshape"};
// 원본 최상위 키다(이 셋뿐이다).
constexpr StringView BasicShapeSourceKeys[] = {"format", "formatVersion", "shape"};
constexpr StringView BasicShapeSourceVersionText = "1";

// 원본 형식 오류다(영어 Log와 InvalidSource).
Result<void> FailShapeSource(AssetImportContext& context, StringView reason) noexcept {
    Log::Error(LogBasicShapeImport, "Basic shape source {Path} is invalid: {Reason}",
               context.Sources()[0].path, reason);
    return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
}

// 원본을 읽어 도형을 out에 쓴다(실패는 진단을 남긴 결과).
Result<void> ReadShapeSource(AssetImportContext& context, BasicShape& out) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const Span<const uint8> bytes = context.Sources()[0].bytes;
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    JsonDocument json(allocator);
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const JsonError parsed = json.Parse(text, options);
    if (!parsed.Succeeded()) {
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Log::Error(LogBasicShapeImport,
                   "Basic shape source {Path} line {Line} column {Column}: {Message}",
                   context.Sources()[0].path, parsed.position.line, parsed.position.column,
                   JsonErrorMessage(parsed.code, JsonSyntax::Json5));
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    const JsonValue root = json.Root();
    if (!root.IsObject()) {
        return FailShapeSource(context, "the top level is not an object");
    }

    for (usize index = 0; index < root.Size(); ++index) {
        bool known = false;
        for (const StringView key : BasicShapeSourceKeys) {
            known = known || root.KeyAt(index) == key;
        }

        if (!known) {
            return FailShapeSource(context, "the top level has an unknown key");
        }
    }

    const JsonValue format = root.Find("format");
    const JsonValue version = root.Find("formatVersion");
    if (!format.IsString() || !(format.GetString() == BasicShapeSourceFormat) ||
        !version.IsNumber() || !(version.RawNumber() == BasicShapeSourceVersionText)) {
        return FailShapeSource(context, "format must be rocks.basic-shape version 1");
    }

    const JsonValue shape = root.Find("shape");
    if (!shape.IsString() || !FindBasicShape(shape.GetString(), out)) {
        return FailShapeSource(
            context, "shape must be one of Cube, Sphere, Cylinder, Cone, Plane and ShaderBall");
    }

    return Result<void>::Success();
}

} // namespace

BasicShapeImporter::BasicShapeImporter() noexcept {
    info_.id = BasicShapeImporterId;
    info_.name = BasicShapeImporterName;
    info_.version = BasicShapeImporterVersion;
    info_.outputType = TypeIdOf<StaticMesh>();
    info_.extensions = Span<const StringView>(BasicShapeExtensions);
}

Result<void> BasicShapeImporter::Import(AssetImportContext& context) noexcept {
    if (context.Sources().Size() != 1) {
        return context.Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }

    BasicShape shape = BasicShape::Cube;
    if (auto read = ReadShapeSource(context, shape); !read) {
        return read;
    }

    Allocator& allocator = context.Registry().ObjectAllocator();
    MeshSource mesh(allocator);
    if (auto built = BuildBasicShapeMesh(shape, mesh); !built) {
        // 고정 기하라 검증 실패는 버그다 — 원인을 남긴다.
        Log::Error(LogBasicShapeImport, "The {Shape} basic shape mesh could not be built ({Error})",
                   BasicShapeName(shape), ErrorCodeName(built.Error()));
        return context.Fail(AssetDiagnosticCode::None, built.Error(), 0);
    }

    SimpleCollision collision(allocator);
    Array<ConvexGeometry> convexes(allocator);
    if (auto built = BuildBasicShapeCollision(shape, collision, convexes); !built) {
        return context.Fail(AssetDiagnosticCode::None, built.Error(), 0);
    }

    // 법선은 원본 값을 쓰고 tangent는 빌드가 짓는다(STD228).
    StaticMeshImportLod lod;
    lod.source = &mesh;
    lod.screenSize = 1.0f;
    lod.build.recomputeNormals = false;
    lod.build.recomputeTangents = true;
    StaticMeshImportSlot slot;
    slot.slotName = BasicShapeSlotName;
    slot.importedSlotName = BasicShapeSlotName;
    StaticMeshImportSpec spec;
    spec.lods = Span<const StaticMeshImportLod>(&lod, 1);
    spec.slots = Span<const StaticMeshImportSlot>(&slot, 1);
    spec.collision = &collision;
    spec.convexes = convexes.View();
    // 빌드가 짓는 라이트맵 UV 채널을 쓴다. UV 0은 면이 겹쳐 라이트맵에 쓸 수 없다.
    spec.lightMapCoordinateIndex = lod.build.dstLightmapIndex;
    auto output = context.Output({}, TypeIdOf<StaticMesh>());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    return ImportStaticMesh(context, output.Value(), spec);
}

Result<void> RegisterBasicShapeImporter(void* state, AssetImporterTable& table,
                                        Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = table.Register(*static_cast<BasicShapeImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
