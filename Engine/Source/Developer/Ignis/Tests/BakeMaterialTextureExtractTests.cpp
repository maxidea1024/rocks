// 머티리얼 텍스처 검사 시험이다(Docs/Design/Ignis 14.9.4·14.9.7절 "텍스처"): 검사·읽기·빌드
// 함수(원본· 쿠킹 데이터·OnlyFirstMip·크기)와 추출 진단(IGN034 이유 2–4와 원인·노드, 조합마다 한
// 번, IGN023 detail 3은 텍스처마다 한 번).
#include "../Private/Texture/BakeTextureBuild.h"
#include "../Private/Texture/BakeTextureInput.h"
#include "../Private/Texture/BakeTextureSource.h"
#include "IgnisExtractFixture.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Material/TextureParameterOverride.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>

using namespace rocks;
namespace bake_material_texture_extract_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

namespace {

constexpr uint64 TestHigh = 0x49474e5458540000ull;
constexpr AssetId RootId{Guid{TestHigh, 1}};
constexpr AssetId FirstInstanceId{Guid{TestHigh, 2}};
constexpr AssetId SecondInstanceId{Guid{TestHigh, 3}};
constexpr AssetId DefaultTextureId{Guid{TestHigh, 4}};
constexpr AssetId EmptyTextureId{Guid{TestHigh, 5}};
constexpr Guid SurfaceParameterId{TestHigh, 0x11};
constexpr uint32 TextureSize = 4;
constexpr uint32 CubeSlices = 6;
constexpr uint64 WrongClass = 2;
constexpr uint64 CannotBuild = 3;
constexpr uint64 NoData = 4;
constexpr uint64 MaterialTextureDetail = 3;
constexpr uint32 CauseShift = 32;

// texel마다 다른 값이다(R32F로 정확한 1 / 64 배수).
Array<LinearColor> MakeTexels(Allocator& allocator, uint32 slices) noexcept {
    Array<LinearColor> texels(allocator);
    const uint32 count = TextureSize * TextureSize * slices;
    for (uint32 index = 0; index < count; ++index) {
        const float value = static_cast<float>(index) / 64.0f;
        CHECK(texels.TryPushBack(LinearColor(value, value + 1.0f, value + 2.0f, 0.5f)).IsOk());
    }

    return texels;
}

BakeTestTextureSpec PlaneSpec(StringView path, const Array<LinearColor>& texels) noexcept {
    BakeTestTextureSpec spec;
    spec.path = path;
    spec.cube = false;
    spec.plainTexture2D = true;
    spec.size = TextureSize;
    spec.slices = static_cast<uint32>(texels.Size()) / (TextureSize * TextureSize);
    spec.texels = texels.View();
    return spec;
}

ObjectHandle RepresentativeOf(Fixture& fixture, AssetId id) noexcept {
    auto package = fixture.set.Open(id);
    auto found = package
                     ? fixture.set.Registry().FindChild(fixture.set.Access(), package.Value(), "")
                     : Result<ObjectHandle>::Failure(package.Error());
    return found ? found.Value() : ObjectHandle{};
}

// 원본도 쿠킹 데이터도 없는 Texture2D다.
bool MakeEmptyTexture(Fixture& fixture, AssetId id, StringView path) noexcept {
    auto logical = ParseLogicalPath(fixture.env.allocator, path);
    return logical && fixture.set.Create(logical.Value(), GeneratedType<Texture2D>::Id(), id);
}

// 텍스처 파라미터 표본 count개(uv·파라미터가 같고 샘플러 출처만 다르다)를 더해 BaseColor에 잇는
// 머티리얼이다. 기본 텍스처는 DefaultTextureId다.
Result<void> BuildTextureGraph(Fixture& fixture, TestMaterialGraph& graph, uint32 count) noexcept {
    auto name = fixture.set.Registry().Names()->TryIntern("Surface");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    constexpr material::SamplerSourceMode Sources[] = {
        material::SamplerSourceMode::FromTextureAsset,
        material::SamplerSourceMode::ClampWorldGroupSettings};
    for (uint32 index = 0; index < count; ++index) {
        material::TextureSampleParameter2DProperties sample(graph.registry.ObjectAllocator());
        sample.texture.assetId = DefaultTextureId;
        sample.parameterName = name.Value();
        sample.parameterId = SurfaceParameterId;
        sample.samplerSource = Sources[index];
        if (auto added =
                graph.Add(TestMaterialNode(index), "Material.TextureSampleParameter2D", sample);
            !added) {
            return added;
        }
    }

    if (count == 1) {
        return graph.Connect(TestMaterialNode(0), "RGB", TestMaterialSurfaceNode, "BaseColor");
    }

    const Guid sum = TestMaterialNode(count);
    const Result<void> steps[] = {
        graph.Add(sum, "Material.Add"), graph.Connect(TestMaterialNode(0), "RGB", sum, "A"),
        graph.Connect(TestMaterialNode(1), "RGB", sum, "B"), graph.ToSurface(sum, "BaseColor")};
    for (const Result<void>& step : steps) {
        if (!step) {
            return Result<void>::Failure(step.Error());
        }
    }

    return Result<void>::Success();
}

// 텍스처 파라미터 머티리얼을 만들고 그래프 참조를 맞춘다(저장이 하는 일).
bool MakeTextureMaterial(Fixture& fixture, uint32 samples) noexcept {
    if (!MakeEmptyTexture(fixture, DefaultTextureId, "/Game/Ignis/T_Default") ||
        !MakeTestMaterial(fixture.set, RootId, "/Game/Ignis/M_Textured",
                          [&](TestMaterialGraph& graph, Material&) noexcept {
                              return BuildTextureGraph(fixture, graph, samples);
                          })) {
        return false;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(fixture.set, opens);
    const MaterialCookGatherContext gather{&fixture.set.Registry(), fixture.set.Access(), &opener};
    bool changed = false;
    return SyncMaterialReferences(gather, RepresentativeOf(fixture, RootId), changed).IsOk();
}

// 텍스처 파라미터를 texture로 바꾼 인스턴스다.
bool MakeTextureInstance(Fixture& fixture, AssetId id, StringView path, AssetId texture) noexcept {
    const ObjectHandle target = RepresentativeOf(fixture, texture);
    return !target.IsNull() &&
           MakeTestInstance(
               fixture.set, id, path, RootId,
               [&](ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle self,
                   MaterialInstance& value) noexcept {
                   auto index = registry.AddElement(access, self, value.textureOverrides);
                   if (!index) {
                       return Result<void>::Failure(index.Error());
                   }

                   auto& item = value.textureOverrides[index.Value()];
                   item.key.ownerAssetId = RootId;
                   item.key.parameterId = SurfaceParameterId;
                   return registry.SetElementReference(access, self, value.textureOverrides,
                                                       index.Value(), item.value, target);
               })
               .IsOk();
}

bool UseMaterial(Fixture& fixture, CornellPart part, AssetId material) noexcept {
    SoftObjectRef<MaterialBase> reference(fixture.env.allocator);
    if (!reference.TryAssign(material, "").IsOk()) {
        return false;
    }

    return fixture.EditPart(part, [&](StaticMeshComponent& component) noexcept {
        return component.SetMaterial(0, reference);
    });
}

const BakeDiagnostic* FindFor(const BakeExtractResult& result, IgnisDiagnosticCode code,
                              AssetId asset) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code && diagnostic.asset == asset) {
            return &diagnostic;
        }
    }

    return nullptr;
}

// 텍스처 하나를 검사하고 빌드한 결과다.
struct BuiltTexture {
    explicit BuiltTexture(Allocator& allocator) noexcept : source(allocator), texture(allocator) {
    }

    bool Describe(Fixture& fixture, AssetId id) noexcept {
        return bake_texture::DescribeBakeTexture(fixture.env.allocator, fixture.set,
                                                 fixture.profile, RepresentativeOf(fixture, id),
                                                 source)
            .IsOk();
    }

    bool Build(Fixture& fixture, const bake_texture::BakeTextureOptions& options = {}) noexcept {
        bake_texture::BakeTextureInput input(fixture.env.allocator);
        return bake_texture::ReadBakeTextureInput(fixture.set, source, options, input, failure)
                   .IsOk() &&
               !failure.failed &&
               bake_texture::BuildBakeTexture(fixture.env.allocator, source, input, options,
                                              texture, failure)
                   .IsOk() &&
               !failure.failed;
    }

    bake_texture::BakeTextureSource source;
    bake_texture::BakeTexture texture;
    bake_texture::BakeTextureFailure failure;
};

} // namespace

// 원본 텍스처: mip 사슬 전체이고, 저장 형식이 R32F라 머티리얼 값은 (r, 0, 0, 1)이다.
TEST(BakeMaterialTextureExtract_BuildFromSource) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    auto id = MakeBakeTestTexture(fixture.set, Seed, PlaneSpec("/Game/Ignis/T_Source", texels));
    REQUIRE(static_cast<bool>(id));
    BuiltTexture built(fixture.env.allocator);
    REQUIRE(built.Describe(fixture, id.Value()));
    REQUIRE(!built.source.failure.failed);
    CHECK(!built.source.cooked && !built.source.composite);
    CHECK(built.source.kind == material::IrTextureKind::Texture2D);
    const material::MaterialTextureExtent extent = built.source.Extent();
    CHECK(extent.x == TextureSize && extent.y == TextureSize && extent.z == 1);
    CHECK(built.source.mips == 3);
    REQUIRE(built.Build(fixture));
    REQUIRE(built.texture.mips.Size() == 3);
    REQUIRE(built.texture.texels.Size() == 16 + 4 + 1);
    for (usize index = 0; index < texels.Size(); ++index) {
        CHECK(built.texture.texels[index] == LinearColor(texels[index].r, 0.0f, 0.0f, 1.0f));
    }

    // 첫 mip만 만드는 방식이다(하늘·IES).
    BuiltTexture first(fixture.env.allocator);
    REQUIRE(first.Describe(fixture, id.Value()));
    REQUIRE(first.Build(fixture, {TextureLinearChannels::Stored, true}));
    CHECK(first.texture.mips.Size() == 1 && first.texture.texels.Size() == texels.Size());
}

// OnlyFirstMip 텍스처(2의 거듭제곱)는 쿠킹처럼 mip 하나다.
TEST(BakeMaterialTextureExtract_OnlyFirstMip) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    auto id = MakeBakeTestTexture(fixture.set, Seed, PlaneSpec("/Game/Ignis/T_FirstMip", texels));
    REQUIRE(static_cast<bool>(id));
    {
        auto borrowed = fixture.set.Registry().ResolveForWrite<Texture>(
            fixture.set.Access(), RepresentativeOf(fixture, id.Value()));
        REQUIRE(static_cast<bool>(borrowed));
        auto value = borrowed.Value().Get();
        REQUIRE(static_cast<bool>(value));
        value.Value()->mipLoadOptions = TextureMipLoadOptions::OnlyFirstMip;
    }

    BuiltTexture built(fixture.env.allocator);
    REQUIRE(built.Describe(fixture, id.Value()));
    CHECK(!built.source.failure.failed && built.source.mips == 1);
    REQUIRE(built.Build(fixture));
    CHECK(built.texture.mips.Size() == 1 && built.texture.texels.Size() == texels.Size());
}

// 쿠킹 데이터만 있으면 저장된 mip을 그대로 풀고, 아무것도 없으면 missing이다.
TEST(BakeMaterialTextureExtract_CookedAndMissing) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_Cooked", texels);
    spec.cooked = true;
    auto id = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(id));
    BuiltTexture built(fixture.env.allocator);
    REQUIRE(built.Describe(fixture, id.Value()));
    REQUIRE(!built.source.failure.failed);
    CHECK(built.source.cooked && built.source.mips == 1);
    REQUIRE(built.Build(fixture));
    REQUIRE(built.texture.texels.Size() == texels.Size());
    for (usize index = 0; index < texels.Size(); ++index) {
        CHECK(built.texture.texels[index] == texels[index]);
    }

    REQUIRE(MakeEmptyTexture(fixture, EmptyTextureId, "/Game/Ignis/T_Empty"));
    BuiltTexture missing(fixture.env.allocator);
    REQUIRE(missing.Describe(fixture, EmptyTextureId));
    CHECK(missing.source.failure.failed && missing.source.failure.missing);
}

// TextureSize의 z는 배열이면 층 수, 3D면 깊이, 그 밖은 1이다.
TEST(BakeMaterialTextureExtract_Extent) {
    SystemAllocator allocator;
    const struct {
        material::IrTextureKind kind;
        uint32 depth;
        uint32 slices;
        uint32 expected;
    } cases[] = {{material::IrTextureKind::Texture2D, 1, 1, 1},
                 {material::IrTextureKind::Texture2DArray, 1, 5, 5},
                 {material::IrTextureKind::Texture3D, 7, 1, 7},
                 {material::IrTextureKind::TextureCube, 1, CubeSlices, 1}};
    for (const auto& item : cases) {
        bake_texture::BakeTextureSource source(allocator);
        source.kind = item.kind;
        source.sizeX = 16;
        source.sizeY = 8;
        source.sizeZ = item.depth;
        source.slices = item.slices;
        const material::MaterialTextureExtent extent = source.Extent();
        CHECK(extent.x == 16 && extent.y == 8 && extent.z == item.expected);
    }
}

// 추출: 쓸 수 있는 원본이면 진단이 없고, 인스턴스 override의 잘못마다 IGN034 이유와 원인이 다르다.
// node는 표본 노드이고 asset은 조합 머티리얼이다.
TEST(BakeMaterialTextureExtract_Diagnostics) {
    enum class Case : uint8 {
        Usable,
        OtherClass,
        Empty,
        CookedShape,
    };
    const struct {
        Case which;
        uint64 detail;
    } cases[] = {
        {Case::Usable, 0},
        {Case::OtherClass, WrongClass},
        {Case::Empty, NoData},
        {Case::CookedShape,
         CannotBuild | (static_cast<uint64>(AssetDiagnosticCode::TypeMismatch) << CauseShift)}};
    for (const auto& item : cases) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        const bool cube = item.which == Case::OtherClass || item.which == Case::CookedShape;
        const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, cube ? CubeSlices : 1);
        BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_Override", texels);
        // CookedShape는 Texture2D 에셋에 cube 쿠킹 데이터를 둔 것이다(손상된 에셋).
        spec.cube = cube;
        spec.plainTexture2D = item.which != Case::OtherClass;
        spec.cooked = item.which == Case::CookedShape;
        AssetId texture = EmptyTextureId;
        if (item.which == Case::Empty) {
            REQUIRE(MakeEmptyTexture(fixture, EmptyTextureId, "/Game/Ignis/T_Empty"));
        } else {
            auto made = MakeBakeTestTexture(fixture.set, Seed, spec);
            REQUIRE(static_cast<bool>(made));
            texture = made.Value();
        }

        REQUIRE(MakeTextureMaterial(fixture, 1));
        REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_First", texture));
        REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTranslationFailed) == 0);
        const bool failed = item.detail != 0;
        CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTextureMissing) == (failed ? 1u : 0u));
        if (!failed) {
            CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
            continue;
        }

        const BakeDiagnostic* diagnostic =
            FindFor(result, IgnisDiagnosticCode::MaterialTextureMissing, FirstInstanceId);
        REQUIRE(diagnostic != nullptr);
        CHECK(diagnostic->detail == item.detail);
        CHECK(diagnostic->severity == IgnisDiagnosticSeverity::Error);
        CHECK(diagnostic->node == TestMaterialNode(0));
    }
}

// 같은 텍스처를 샘플러 출처 둘로 읽어도(slot 둘) 진단은 조합마다 하나다.
TEST(BakeMaterialTextureExtract_OncePerCombo) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(MakeEmptyTexture(fixture, EmptyTextureId, "/Game/Ignis/T_Empty"));
    REQUIRE(MakeTextureMaterial(fixture, 2));
    REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_First", EmptyTextureId));
    REQUIRE(
        MakeTextureInstance(fixture, SecondInstanceId, "/Game/Ignis/MI_Second", EmptyTextureId));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, SecondInstanceId));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTextureMissing) == 2);
    CHECK(FindFor(result, IgnisDiagnosticCode::MaterialTextureMissing, FirstInstanceId) != nullptr);
    CHECK(FindFor(result, IgnisDiagnosticCode::MaterialTextureMissing, SecondInstanceId) !=
          nullptr);
}

// 원본 없는 텍스처를 두 조합이 써도 IGN023 detail 3은 한 번이고 오류가 아니다.
TEST(BakeMaterialTextureExtract_CookedWarnsOnce) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_Cooked", texels);
    spec.cooked = true;
    auto texture = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(texture));
    REQUIRE(MakeTextureMaterial(fixture, 1));
    REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_First", texture.Value()));
    REQUIRE(
        MakeTextureInstance(fixture, SecondInstanceId, "/Game/Ignis/MI_Second", texture.Value()));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, SecondInstanceId));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTextureMissing) == 0);
    REQUIRE(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 1);
    const BakeDiagnostic* warning = FindCode(result, IgnisDiagnosticCode::TextureSourceMissing);
    CHECK(warning->detail == MaterialTextureDetail);
    CHECK(warning->severity == IgnisDiagnosticSeverity::Warning);
}

} // namespace bake_material_texture_extract_tests_file
