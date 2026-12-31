#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/Import/BasicShapeImporter.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>

// 기본 도형 원본 임포터 시험이다(Docs/Design/RocksStrata 36.3절 24 STD227·36.4절): 다섯 도형 원본이
// StaticMesh 하나(원본 LOD 하나·슬롯 "Material"·도형별 단순 충돌)를 만들고, 원본 형식 오류(문법·
// 최상위 키·format·formatVersion·모르는 shape)는 InvalidSource다. 임포터 정보(이름·확장자·출력
// 타입)도 본다.

using namespace rocks;

namespace basic_shape_importer_tests_file {

namespace {

// 가짜 임포트 문맥이다(원본 한 개, 출력은 미리 만든 메시, bulk는 메모리).
class ShapeImportContext final : public AssetImportContext {
public:
    ShapeImportContext(ObjectRegistry& registry, ObjectHandle output, Allocator& allocator,
                       StringView text) noexcept
        : bulk(allocator), registry_(registry), access_(registry.OwnerAccess()), output_(output) {
        source_.path = "Shape.rshape";
        source_.bytes =
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return Span<const AssetImportSource>(&source_, 1);
    }

    const void* Options() const noexcept override {
        return nullptr;
    }

    bool IsReimport() const noexcept override {
        return false;
    }

    ObjectRegistry& Registry() noexcept override {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView, TypeId type) noexcept override {
        ++outputs;
        outputType = type;
        return Result<ObjectHandle>::Success(output_);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle target, Array<uint8>&& raw) noexcept override {
        if (target != output_) {
            return Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
        }

        return bulk.Add(Move(raw));
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64) noexcept override {
        ++failCount;
        if (failCount == 1) {
            failCode = code;
        }

        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId) noexcept override {
        (void)Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> EditAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize GroupSize() const noexcept override {
        return 1;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize) const noexcept override {
        return {};
    }

    MemoryBulkSource bulk;
    uint32 outputs = 0;
    TypeId outputType{};
    uint32 failCount = 0;
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;

private:
    AssetImportSource source_{};
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    ObjectHandle output_;
};

// 메시 타입을 등록한 registry와 출력 StaticMesh 하나다.
struct ShapeImportScene {
    ShapeImportScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x53484150ull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }

        if (ready && registry.Get() != nullptr) {
            auto mesh =
                registry->NewObject<StaticMesh>(registry->OwnerAccess(), TypeIdOf<StaticMesh>());
            ready = mesh.IsOk();
            if (ready) {
                output = mesh.Value().Handle();
                root = Move(mesh.Value());
            }
        } else {
            ready = false;
        }
    }

    ~ShapeImportScene() noexcept {
        root.Reset();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    StaticMesh* Mesh() noexcept {
        auto borrowed = registry->ResolveForWrite<StaticMesh>(registry->OwnerAccess(), output);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> registry;
    ObjectHandle output{};
    RootRef<StaticMesh> root;
    bool ready = false;
};

struct ShapeSourceCase {
    StringView text;
    StringView shape;
};

} // namespace

TEST(BasicShapeImporter_Info) {
    const BasicShapeImporter importer;
    const AssetImporterInfo& info = importer.Info();
    CHECK(info.name == BasicShapeImporterName);
    CHECK(info.outputType == TypeIdOf<StaticMesh>());
    REQUIRE(info.extensions.Size() == 1);
    CHECK(info.extensions[0] == StringView("rshape"));
}

TEST(BasicShapeImporter_ImportsEveryShape) {
    constexpr ShapeSourceCase cases[] = {
        {R"({format: "rocks.basic-shape", formatVersion: 1, shape: "Cube"})", "Cube"},
        {R"({format: "rocks.basic-shape", formatVersion: 1, shape: "Sphere"})", "Sphere"},
        {R"({format: "rocks.basic-shape", formatVersion: 1, shape: "Cylinder"})", "Cylinder"},
        {R"({format: "rocks.basic-shape", formatVersion: 1, shape: "Cone"})", "Cone"},
        {R"({format: "rocks.basic-shape", formatVersion: 1, shape: "ShaderBall"})", "ShaderBall"},
        // JSON5 주석·끝 쉼표를 받는다.
        {"// Plane\n{format: \"rocks.basic-shape\", formatVersion: 1, shape: \"Plane\",}",
         "Plane"}};
    for (const ShapeSourceCase& item : cases) {
        ShapeImportScene scene;
        REQUIRE(scene.ready);
        ShapeImportContext context(*scene.registry, scene.output, scene.allocator, item.text);
        BasicShapeImporter importer;
        REQUIRE(importer.Import(context));
        CHECK(context.failCount == 0);
        CHECK(context.outputs == 1);
        CHECK(context.outputType == TypeIdOf<StaticMesh>());
        StaticMesh* mesh = scene.Mesh();
        REQUIRE(mesh != nullptr);
        CHECK(mesh->sourceLods.Size() == 1);
        CHECK(mesh->materialSlots.Size() == 1);
        CHECK(mesh->lightMapCoordinateIndex == 1);
        CHECK(mesh->lightMapResolution == StaticMeshDefaultLightMapResolution);
        CHECK(mesh->simpleCollision.ElementCount() == 1);
        const bool round = item.shape == StringView("Cylinder") ||
                           item.shape == StringView("Cone") ||
                           item.shape == StringView("ShaderBall");
        CHECK((mesh->simpleCollision.convexes.Size() == 1) == round);
        CHECK((mesh->simpleCollision.spheres.Size() == 1) == (item.shape == StringView("Sphere")));
    }
}

TEST(BasicShapeImporter_RejectsBadSources) {
    constexpr StringView bad[] = {
        "{format: \"rocks.basic-shape\", formatVersion: 1, shape: \"Cube\"",
        "[1, 2]",
        R"({format: "rocks.basic-shape", formatVersion: 1, shape: "Cube", size: 2})",
        R"({format: "rocks.material-source", formatVersion: 1, shape: "Cube"})",
        R"({format: "rocks.basic-shape", formatVersion: 2, shape: "Cube"})",
        R"({format: "rocks.basic-shape", formatVersion: 1, shape: "Torus"})",
        R"({format: "rocks.basic-shape", formatVersion: 1, shape: "cube"})",
        R"({format: "rocks.basic-shape", formatVersion: 1})"};
    for (const StringView text : bad) {
        ShapeImportScene scene;
        REQUIRE(scene.ready);
        ShapeImportContext context(*scene.registry, scene.output, scene.allocator, text);
        BasicShapeImporter importer;
        CHECK(!importer.Import(context));
        CHECK(context.failCount == 1);
        CHECK(context.failCode == AssetDiagnosticCode::InvalidSource);
        CHECK(context.outputs == 0);
    }
}

} // namespace basic_shape_importer_tests_file
