// 엔진 기본 머티리얼(M_DefaultSurface)의 격자 색 시험이다(Docs/Design/MaterialSystem 11.3절 EC4b):
// 저장소 원본을 임포트하고 번역해 CPU 해석기로 BaseColor를 읽는다. 칸 경계에 정확히 놓인 평평한
// 면이 위치 오차에도 한 칸의 색인지, 면 위의 격자선은 제자리인지 본다.
#include "../Private/Material/BakeContextTable.h"
#include "../Private/Material/BakeMaterialEvaluator.h"
#include "BakeMaterialTestInputs.h"
#include "IgnisExtractFixture.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetImporter.h>
#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialSourceImporter.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_default_surface_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using rocks::ignis_extract_test::Fixture;

namespace {

constexpr StringView SourcePath = "SourceArt/Materials/M_DefaultSurface.rmaterial";
constexpr uint64 MaxSourceBytes = 1024u * 1024u;
// 격자 한 칸(cm)과 두 회색이다(원본의 값).
constexpr double GridCell = 100.0;
constexpr float GridDark = 0.2f;
constexpr float GridLight = 0.5f;
constexpr float GrayTolerance = 1.0e-4f;
// 면을 안쪽으로 미는 거리(cm)와, 그보다 작은 위치 오차다.
constexpr double SurfaceStep = 1.0;
constexpr double PositionError = 0.25;
constexpr uint32 Axes = 3;
// Double 성분 하나의 word 수(tile·offset)다.
constexpr uint32 DoubleWords = 2;

// 이 파일에서 Engine 폴더까지의 단계 수다(파일 이름·Tests·Ignis·Developer·Source).
constexpr uint32 LevelsBelowEngine = 5;

bool ReadSource(Allocator& allocator, Array<uint8>& out) noexcept {
    const StringView file(__FILE__);
    usize cut = file.ByteCount();
    for (uint32 level = 0; level < LevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && file.Data()[cut - 1] != '/' && file.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    String path(allocator);
    bool existed = false;
    return path.TryAssign(StringView(file.Data(), cut)).IsOk() &&
           path.TryAppend(SourcePath).IsOk() &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxSourceBytes, out, existed)
               .IsOk() &&
           existed;
}

// 원본 하나를 set의 새 Material 패키지로 들이는 임포트 문맥이다.
class DefaultSurfaceImport final : public AssetImportContext {
public:
    DefaultSurfaceImport(EditorPackageSet& set, Span<const uint8> bytes) noexcept
        : set_(set), access_(set.Access()), source_{DefaultImportSourceRole, SourcePath, bytes} {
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
        return set_.Registry();
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView key, TypeId type) noexcept override {
        if (!key.IsEmpty() || !output.IsNull()) {
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }

        auto path =
            ParseLogicalPath(set_.Registry().ObjectAllocator(), "/Game/Ignis/M_DefaultSurface");
        if (!path) {
            return Result<ObjectHandle>::Failure(path.Error());
        }

        auto package = set_.Create(path.Value(), type, MaterialId);
        if (!package) {
            return Result<ObjectHandle>::Failure(package.Error());
        }

        auto made = set_.Registry().FindChild(access_, package.Value(), "");
        output = made ? made.Value() : ObjectHandle{};
        return made;
    }

    Result<BulkDataRef> AddBulk(ObjectHandle, Array<uint8>&&) noexcept override {
        return Result<BulkDataRef>::Failure(ErrorCode::Unsupported);
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Fail(AssetDiagnosticCode, ErrorCode error, uint64) noexcept override {
        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId) noexcept override {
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
        return AssetId{};
    }

    ObjectHandle output{};

private:
    static constexpr AssetId MaterialId{Guid{0x49474e4453000000ull, 1}};

    EditorPackageSet& set_;
    ObjectAccessContext access_;
    AssetImportSource source_;
};

// 칸마다 평가할 표면 점이다.
struct SurfacePoints {
    uint32 positions[BakeMaterialLanes][Axes * DoubleWords] = {};
    uint32 normals[BakeMaterialLanes][Axes] = {};
    uint32 count = 0;

    void Add(const Vec3d& position, const Vec3& normal) noexcept {
        REQUIRE(count < BakeMaterialLanes);
        const double place[Axes] = {position.x, position.y, position.z};
        const float direction[Axes] = {normal.x, normal.y, normal.z};
        for (uint32 axis = 0; axis < Axes; ++axis) {
            const material::MaterialDoubleParts parts = material::SplitMaterialDouble(place[axis]);
            positions[count][axis * DoubleWords] = Bits(parts.tile);
            positions[count][axis * DoubleWords + 1] = Bits(parts.offset);
            normals[count][axis] = Bits(direction[axis]);
        }

        ++count;
    }
};

// 원본을 임포트·번역한 평가기다.
struct DefaultSurface {
    DefaultSurface() noexcept
        : opener(fixture.set, opens), catalog(allocator, *fixture.set.Registry().Names()) {
        ready = fixture.ready && catalog.Initialize().IsOk() && Load();
    }

    bool Load() noexcept {
        Array<uint8> bytes(allocator);
        if (!ReadSource(allocator, bytes)) {
            return false;
        }

        DefaultSurfaceImport imported(fixture.set, bytes.View());
        MaterialSourceImporter importer;
        MaterialTranslationPrepared prepared(allocator);
        const MaterialCookGatherContext gather{&fixture.set.Registry(), fixture.set.Access(),
                                               &opener, &catalog.Nodes()};
        if (!importer.Import(imported) || !prepared.Prepare(gather, catalog, imported.output)) {
            return false;
        }

        material::MaterialTranslationTarget target = MakeMaterialTranslationTarget(
            material::MaterialQualityLevel::None, fixture.Formats()[0]);
        target.lightBake = true;
        if (!material::TranslateMaterial(
                allocator,
                prepared.Input(catalog, *fixture.set.Registry().Names(), nullptr, target),
                translation) ||
            !translation.succeeded) {
            return false;
        }

        for (const material::IrResult& result : translation.module.Results()) {
            if (result.entry == material::IrEntry::Surface && result.slot == "BaseColor") {
                baseColor = result.value;
            }
        }

        return baseColor != material::NoIrValue && table.Build(BakeMaterialUse::Surface).IsOk() &&
               evaluator
                   .Prepare(translation.module, Span<const material::IrValueId>(&baseColor, 1),
                            table)
                   .IsOk();
    }

    // points를 평가한다. 색은 Gray가 준다.
    Result<void> Run(const SurfacePoints& points) noexcept {
        TestInputs inputs;
        inputs.Set("WorldPosition", points.positions[0], Axes * DoubleWords, points.count);
        inputs.Set("VertexNormal", points.normals[0], Axes, points.count);
        BakeMaterialBatch batch;
        batch.kind = BakeMaterialBatchKind::Vertex;
        batch.laneCount = points.count;
        return evaluator.Evaluate(batch, inputs);
    }

    float Gray(uint32 lane) const noexcept {
        return FloatOf(evaluator.Slot(baseColor).Lane(lane)[0]);
    }

    Fixture fixture;
    Allocator& allocator = fixture.env.allocator;
    uint64 opens = 0;
    EditorDependencyOpener opener;
    MaterialCookCatalog catalog;
    material::MaterialTranslation translation{allocator};
    BakeContextTable table{allocator};
    BakeMaterialEvaluator evaluator{allocator};
    material::IrValueId baseColor = material::NoIrValue;
    bool ready = false;
};

bool IsGray(float actual, float expected) noexcept {
    const float difference = actual - expected;
    return difference <= GrayTolerance && difference >= -GrayTolerance;
}

} // namespace

// 축에 수직인 면이 칸 경계에 놓이면, 위치가 조금 흔들려도 면 안쪽 칸의 색 하나다.
TEST(BakeDefaultSurface_FaceOnCellBoundaryKeepsOneCell) {
    DefaultSurface surface;
    REQUIRE(surface.ready);
    constexpr double Boundaries[] = {-300.0, 0.0, 1000000.0};
    constexpr float Directions[] = {1.0f, -1.0f};
    constexpr double Errors[] = {-PositionError, 0.0, PositionError};
    SurfacePoints points;
    float expected[BakeMaterialLanes] = {};
    for (uint32 axis = 0; axis < Axes; ++axis) {
        for (const double boundary : Boundaries) {
            for (const float direction : Directions) {
                // 나머지 두 축은 0번 칸의 가운데라 짝홀은 이 축의 칸이 정한다.
                const int64 cell = static_cast<int64>(
                    math::Floor((boundary - direction * SurfaceStep) / GridCell));
                for (const double error : Errors) {
                    double place[Axes] = {GridCell / 2.0, GridCell / 2.0, GridCell / 2.0};
                    float normal[Axes] = {};
                    place[axis] = boundary + error;
                    normal[axis] = direction;
                    expected[points.count] = (cell & 1) == 0 ? GridDark : GridLight;
                    points.Add(Vec3d(place[0], place[1], place[2]),
                               Vec3(normal[0], normal[1], normal[2]));
                }
            }
        }
    }

    REQUIRE(surface.Run(points));
    for (uint32 lane = 0; lane < points.count; ++lane) {
        CHECK(IsGray(surface.Gray(lane), expected[lane]));
    }
}

// 면 위의 격자선은 칸 경계 그대로다(미는 방향이 법선이라 면 방향으로는 움직이지 않는다).
TEST(BakeDefaultSurface_LinesOnTheFaceStayOnCellBoundaries) {
    DefaultSurface surface;
    REQUIRE(surface.ready);
    const Vec3 up(0.0f, 0.0f, 1.0f);
    SurfacePoints points;
    points.Add(Vec3d(GridCell - PositionError, GridCell / 2.0, 0.0), up);
    points.Add(Vec3d(GridCell + PositionError, GridCell / 2.0, 0.0), up);
    points.Add(Vec3d(GridCell / 2.0, GridCell - PositionError, 0.0), up);
    points.Add(Vec3d(GridCell / 2.0, GridCell + PositionError, 0.0), up);
    REQUIRE(surface.Run(points));
    // z = 0 윗면은 -1번 칸이라 (0, 0) 칸이 밝다.
    CHECK(IsGray(surface.Gray(0), GridLight));
    CHECK(IsGray(surface.Gray(1), GridDark));
    CHECK(IsGray(surface.Gray(2), GridLight));
    CHECK(IsGray(surface.Gray(3), GridDark));
}

} // namespace bake_default_surface_tests_file
