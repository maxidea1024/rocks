// 머티리얼 텍스처 검사 시험이다(Docs/Design/Ignis 14.9.4·14.9.7절 "텍스처"): 검사·읽기·빌드
// 함수(원본·쿠킹 데이터의 mip 사슬·OnlyFirstMip·저장 채널·크기)와 추출 진단(IGN034 이유 2–4와
// 원인·노드, 조합마다 한 번, IGN023 detail 3은 텍스처마다 한 번). 풀 수 없는 합성 참조는 시험이
// 없다(시험 패키지로는 끊긴 참조를 만들 수 없다 — 14.8.4절과 같다).
#include "ExtractBothWays.h"
#include "../Private/Extract/Cache/BakeExtractCache.h"
#include "../Private/Extract/ExtractGameLane.h"
#include "../Private/Texture/BakeTextureBuild.h"
#include "../Private/Texture/BakeTextureInput.h"
#include "../Private/Bulk/BakeBulk.h"
#include "../Private/Bulk/BakeBulkReader.h"
#include "../Private/Texture/BakeTextureSource.h"
#include "IgnisMaterialExtractFixture.h"
#include "IgnisNuggetScene.h"
#include "SavedAssetFixture.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <GraphicsTypes/GraphicsPlatform.h>
#include <Material/TextureParameterOverride.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>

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
constexpr uint64 RenderTarget = 5;
constexpr uint64 MaterialTextureDetail = 3;
constexpr uint32 CauseShift = 32;
// 상주 꼬리 bulk에서 mip 앞에 두는 빈 byte 수와 그 값이다(tailOffset이 쓰이는지 본다).
constexpr usize TailPadding = 16;
constexpr uint8 TailPaddingByte = 0xCD;
// 패키지에 없는 bulk 번호를 만드는 값이다.
constexpr uint32 UnknownBulkOffset = 1000;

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

// 대표 텍스처 객체를 고치고, 에디터처럼 저장하지 않은 편집으로 표시한다.
template <class Fn>
bool EditTexture(Fixture& fixture, AssetId id, Fn&& fn) noexcept {
    auto borrowed = fixture.set.Registry().ResolveForWrite<Texture>(fixture.set.Access(),
                                                                    RepresentativeOf(fixture, id));
    if (!borrowed) {
        return false;
    }

    auto value = borrowed.Value().Get();
    return value && fn(*value.Value()) && fixture.set.MarkDirty(id).IsOk();
}

// 쿠킹 데이터만 있는 텍스처(mip 0은 자기 bulk)에 상주 꼬리 mip을 1 × 1까지 더한다. 꼬리 mip은 bulk
// 하나에 있고 저마다 앞에 빈 byte가 있다. texels는 mip 1부터 이어 붙인 값이다.
bool AddTailMips(Fixture& fixture, AssetId id, Span<const LinearColor> texels) noexcept {
    Allocator& allocator = fixture.env.allocator;
    Array<uint8> bytes(allocator);
    Array<TextureMipData> mips(allocator);
    usize first = 0;
    for (uint32 size = TextureSize / 2; size != 0; size /= 2) {
        const usize count = usize{size} * size;
        for (usize index = 0; index < TailPadding; ++index) {
            if (!bytes.TryPushBack(TailPaddingByte)) {
                return false;
            }
        }

        TextureMipData mip;
        mip.sizeX = size;
        mip.sizeY = size;
        mip.sizeZ = 1;
        mip.tailOffset = bytes.Size();
        if (!ignis_test::detail::TextureBytes(texels.Slice(first, count),
                                              graphics::PixelFormat::RGBA32Float, bytes)) {
            return false;
        }

        mip.byteSize = bytes.Size() - mip.tailOffset;
        if (!mips.TryPushBack(mip)) {
            return false;
        }

        first += count;
    }

    auto staged = fixture.set.StageBulk(id, Move(bytes));
    return staged && EditTexture(fixture, id, [&](Texture& texture) noexcept {
               TexturePlatformData& data = texture.platformData;
               data.tailBulk = staged.Value();
               data.residentTailMips = static_cast<uint32>(mips.Size());
               data.numMips = data.residentTailMips + 1;
               return data.mips.TryAppend(mips.View()).IsOk();
           });
}

// 원본도 쿠킹 데이터도 없는 Texture2D다.
bool MakeEmptyTexture(Fixture& fixture, AssetId id, StringView path) noexcept {
    auto logical = ParseLogicalPath(fixture.env.allocator, path);
    return logical && fixture.set.Create(logical.Value(), GeneratedType<Texture2D>::Id(), id);
}

// 텍스처 파라미터 표본 count개(uv·파라미터가 같고 샘플러 출처만 다르다)를 더해 BaseColor에 잇는
// 머티리얼이다. 기본 텍스처는 DefaultTextureId다. 표본은 모두 mipMode로 mip을 고른다.
Result<void> BuildTextureGraph(Fixture& fixture, TestMaterialGraph& graph, uint32 count,
                               material::TextureMipValueMode mipMode) noexcept {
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
        sample.mipValueMode = mipMode;
        sample.constMipValue = mipMode == material::TextureMipValueMode::None ? -1 : 1;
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
bool MakeTextureMaterial(
    Fixture& fixture, uint32 samples,
    material::TextureMipValueMode mipMode = material::TextureMipValueMode::None) noexcept {
    if (!MakeEmptyTexture(fixture, DefaultTextureId, "/Game/Ignis/T_Default") ||
        !MakeTestMaterial(fixture.set, RootId, "/Game/Ignis/M_Textured",
                          [&](TestMaterialGraph& graph, Material&) noexcept {
                              return BuildTextureGraph(fixture, graph, samples, mipMode);
                          })) {
        return false;
    }

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return false;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(fixture.set, opens);
    const MaterialCookGatherContext gather{&fixture.set.Registry(), fixture.set.Access(), &opener,
                                           nodes.Value().Get()};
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

const BakeDiagnostic* FindFor(const BakeExtractResult& result, IgnisDiagnosticCode code,
                              AssetId asset) noexcept {
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code && diagnostic.asset == asset) {
            return &diagnostic;
        }
    }

    return nullptr;
}

// 창구 없이 bulk를 읽는다.
class FileBulkReader final : public bake_bulk::BakeBulkReader {
public:
    explicit FileBulkReader(platform::FileSystem& files) noexcept : files_(files) {
    }

    Result<void> Read(const bake_bulk::BakeBulk& bulk, Array<uint8>& out) noexcept override {
        return bake_bulk::ReadBakeBulk(files_, bulk, out);
    }

private:
    platform::FileSystem& files_;
};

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
        Array<bake_bulk::BakeBulk> bulks(fixture.env.allocator);
        if (!bake_texture::LocateBakeTexture(fixture.set, source, options, bulks)) {
            return false;
        }

        for (bake_bulk::BakeBulk& bulk : bulks) {
            if (bulk.state == bake_bulk::BakeBulkState::Unsaved &&
                !bake_bulk::CopyBakeBulk(fixture.set, bulk)) {
                return false;
            }
        }

        FileBulkReader reader(fixture.set.Files());
        bake_texture::BakeTextureInput input(fixture.env.allocator);
        return bake_texture::ReadBakeTextureInput(reader, source, options, bulks.View(), input,
                                                  failure)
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

// 원본 텍스처: mip 사슬 전체이고, 저장 형식이 RGBA32F라 머티리얼 값은 원본 texel 그대로다.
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
        CHECK(built.texture.texels[index] == texels[index]);
    }

    // 첫 mip만 만드는 방식이다(하늘·IES).
    BuiltTexture first(fixture.env.allocator);
    REQUIRE(first.Describe(fixture, id.Value()));
    REQUIRE(first.Build(fixture, {TextureLinearChannels::Stored, true}));
    CHECK(first.texture.mips.Size() == 1 && first.texture.texels.Size() == texels.Size());
}

// OnlyFirstMip 텍스처(2의 거듭제곱)는 쿠킹처럼 mip 하나다. 텍스처 값 Default는 LOD 그룹 값이다.
TEST(BakeMaterialTextureExtract_OnlyFirstMip) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    auto id = MakeBakeTestTexture(fixture.set, Seed, PlaneSpec("/Game/Ignis/T_FirstMip", texels));
    REQUIRE(static_cast<bool>(id));
    constexpr auto Only = TextureMipLoadOptions::OnlyFirstMip;
    constexpr auto All = TextureMipLoadOptions::AllMips;
    constexpr uint32 Chain = 3;
    const struct {
        TextureMipLoadOptions texture;
        TextureMipLoadOptions group;
        uint32 mips;
    } cases[] = {{Only, All, 1},
                 {TextureMipLoadOptions::Default, Only, 1},
                 {TextureMipLoadOptions::Default, All, Chain},
                 {All, Only, Chain}};
    for (const auto& item : cases) {
        TextureLodGroup group;
        group.mipLoadOptions = item.group;
        REQUIRE(fixture.profile.textureLodGroups.InsertOrAssign(TextureGroup::World, group));
        REQUIRE(EditTexture(fixture, id.Value(), [&](Texture& texture) noexcept {
            texture.mipLoadOptions = item.texture;
            return true;
        }));
        BuiltTexture built(fixture.env.allocator);
        REQUIRE(built.Describe(fixture, id.Value()));
        CHECK(!built.source.failure.failed && built.source.mips == item.mips);
        REQUIRE(built.Build(fixture));
        CHECK(built.texture.mips.Size() == item.mips);
        CHECK(built.texture.mips[0].sizeX == TextureSize);
    }
}

// 저장 채널(IGD57): 머티리얼은 view swizzle 없는 값을 읽고, ASTC 노멀 배치만 Y를 G로 옮긴다. 그래서
// 노멀은 BC5와 ASTC에서 같고, 비압축 배치는 B·A가 원본 값 그대로다. 단일 채널은 (r, 0, 0, 1)이다.
TEST(BakeMaterialTextureExtract_StoredChannels) {
    const LinearColor normal(0.75f, 0.25f, 0.5f, 0.125f);
    const LinearColor gray(0.25f, 0.25f, 0.25f, 1.0f);
    const struct {
        LinearColor texel;
        TextureCompressionSettings compression;
        TextureGroup group;
        bool android;
        bool uncompressed;
        LinearColor expected;
    } cases[] = {
        {normal, TextureCompressionSettings::Normalmap, TextureGroup::World, false, false,
         LinearColor(0.75f, 0.25f, 0.0f, 1.0f)},
        {normal, TextureCompressionSettings::Normalmap, TextureGroup::World, true, false,
         LinearColor(0.75f, 0.25f, 0.0f, 1.0f)},
        {normal, TextureCompressionSettings::Normalmap, TextureGroup::World, false, true, normal},
        {gray, TextureCompressionSettings::Grayscale, TextureGroup::EightBitData, false, false,
         LinearColor(0.25f, 0.0f, 0.0f, 1.0f)}};
    SystemAllocator allocator;
    for (const auto& item : cases) {
        bake_texture::BakeTextureSource source(allocator);
        source.mips = 1;
        source.settings.format = TextureSourceFormat::RGBA32F;
        source.settings.sizeX = TextureSize;
        source.settings.sizeY = TextureSize;
        source.settings.numSlices = 1;
        source.settings.srgb = false;
        source.settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
        source.settings.compression = item.compression;
        source.settings.compressionNone = item.uncompressed;
        source.settings.lodGroup = item.group;
        if (item.android) {
            source.settings.cookPlatform = static_cast<uint8>(graphics::GraphicsPlatform::Android);
        }

        Array<LinearColor> texels(allocator);
        for (uint32 index = 0; index < TextureSize * TextureSize; ++index) {
            REQUIRE(texels.TryPushBack(item.texel).IsOk());
        }

        bake_texture::BakeTextureInput input(allocator);
        REQUIRE(ignis_test::detail::TextureBytes(texels.View(), graphics::PixelFormat::RGBA32Float,
                                                 input.bytes)
                    .IsOk());
        bake_texture::BakeTexture built(allocator);
        bake_texture::BakeTextureFailure failure;
        REQUIRE(
            bake_texture::BuildBakeTexture(allocator, source, input, {}, built, failure).IsOk());
        REQUIRE(!failure.failed && built.texels.Size() == texels.Size());
        for (const LinearColor& texel : built.texels) {
            CHECK(texel == item.expected);
        }
    }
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

// 쿠킹 데이터의 mip 사슬: 자기 bulk가 있는 mip과 상주 꼬리 bulk의 mip을 저장된 순서로 모두 푼다.
TEST(BakeMaterialTextureExtract_CookedMips) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_CookedMips", texels);
    spec.cooked = true;
    auto id = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(id));
    // mip 1(2 × 2)과 mip 2(1 × 1)다. mip 0에 없는 값이라 섞이면 드러난다.
    const LinearColor tail[] = {
        LinearColor(10.0f, 11.0f, 12.0f, 13.0f), LinearColor(20.0f, 21.0f, 22.0f, 23.0f),
        LinearColor(30.0f, 31.0f, 32.0f, 33.0f), LinearColor(40.0f, 41.0f, 42.0f, 43.0f),
        LinearColor(50.0f, 51.0f, 52.0f, 53.0f)};
    const Span<const LinearColor> tailTexels(tail);
    REQUIRE(AddTailMips(fixture, id.Value(), tailTexels));

    BuiltTexture built(fixture.env.allocator);
    REQUIRE(built.Describe(fixture, id.Value()));
    REQUIRE(!built.source.failure.failed);
    CHECK(built.source.cooked && built.source.mips == 3);
    const material::MaterialTextureExtent extent = built.source.Extent();
    CHECK(extent.x == TextureSize && extent.y == TextureSize && extent.z == 1);
    REQUIRE(built.Build(fixture));
    REQUIRE(built.texture.mips.Size() == 3);
    REQUIRE(built.texture.texels.Size() == texels.Size() + tailTexels.Size());
    CHECK(built.texture.mips[1].sizeX == 2 && built.texture.mips[2].sizeX == 1);
    for (usize index = 0; index < built.texture.texels.Size(); ++index) {
        const LinearColor& expected =
            index < texels.Size() ? texels[index] : tailTexels[index - texels.Size()];
        CHECK(built.texture.texels[index] == expected);
    }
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
        RenderTarget,
        CookedShape,
        MissingBulk,
    };
    // 정한 mip을 읽는 표본은 텍스처의 크기도 묻는다. 텍스처가 잘못이면 크기가 0이라는 진단을 따로
    // 내지 않고 같은 진단 하나만 낸다.
    constexpr material::TextureMipValueMode MipModes[] = {material::TextureMipValueMode::None,
                                                          material::TextureMipValueMode::MipLevel};
    const struct {
        Case which;
        uint64 detail;
    } cases[] = {
        {Case::Usable, 0},
        {Case::OtherClass, WrongClass},
        {Case::Empty, NoData},
        {Case::RenderTarget, RenderTarget},
        {Case::CookedShape,
         CannotBuild | (static_cast<uint64>(AssetDiagnosticCode::TypeMismatch) << CauseShift)},
        // 검사는 byte를 읽지 않으므로 없는 bulk는 표면 단계가 빌드하다 안다(이유 3, 원인 있음).
        {Case::MissingBulk,
         CannotBuild | (static_cast<uint64>(AssetDiagnosticCode::InvalidSource) << CauseShift)}};
    for (const material::TextureMipValueMode mipMode : MipModes) {
        for (const auto& item : cases) {
            Fixture fixture;
            REQUIRE(fixture.ready);
            REQUIRE(fixture.Build());
            const bool cube = item.which == Case::OtherClass || item.which == Case::CookedShape;
            const Array<LinearColor> texels =
                MakeTexels(fixture.env.allocator, cube ? CubeSlices : 1);
            BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_Override", texels);
            // CookedShape는 Texture2D 에셋에 cube 쿠킹 데이터를 둔 것이다(손상된 에셋).
            spec.cube = cube;
            spec.plainTexture2D = item.which != Case::OtherClass;
            spec.cooked = item.which == Case::CookedShape;
            AssetId texture = EmptyTextureId;
            if (item.which == Case::Empty) {
                REQUIRE(MakeEmptyTexture(fixture, EmptyTextureId, "/Game/Ignis/T_Empty"));
            } else if (item.which == Case::RenderTarget) {
                auto path = ParseLogicalPath(fixture.env.allocator, "/Game/Ignis/RT_Override");
                REQUIRE((path && fixture.set.Create(path.Value(),
                                                    GeneratedType<RenderTargetTexture2D>::Id(),
                                                    EmptyTextureId)));
            } else {
                auto made = MakeBakeTestTexture(fixture.set, Seed, spec);
                REQUIRE(static_cast<bool>(made));
                texture = made.Value();
            }

            if (item.which == Case::MissingBulk) {
                REQUIRE(EditTexture(fixture, texture, [](Texture& value) noexcept {
                    value.source.bulk.bulkId += UnknownBulkOffset;
                    return true;
                }));
            }

            REQUIRE(MakeTextureMaterial(fixture, 1, mipMode));
            REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_First", texture));
            REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
            BakeExtractResult result;
            REQUIRE(fixture.Extract(result).IsOk());
            PrintDiagnostics(result);
            CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTranslationFailed) == 0);
            const bool failed = item.detail != 0;
            CHECK(CountCode(result, IgnisDiagnosticCode::MaterialTextureMissing) ==
                  (failed ? 1u : 0u));
            // 원본이 없다는 경고는 차원이 어긋난 쿠킹 데이터에도 그대로 나온다(둘 다 에셋의
            // 문제다).
            CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) ==
                  (item.which == Case::CookedShape ? 1u : 0u));
            // 막힌 추출에는 표면이 없다.
            CHECK(result.scene.materialSurfaces.IsEmpty() == failed);
            if (!failed) {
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

// 텍스처 상한을 1 byte로 줄여(조합마다 한 묶음) 다시 빌드해도 장면 byte가 같다.
TEST(BakeMaterialTextureExtract_BatchesKeepBytes) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_First", texels);
    auto first = MakeBakeTestTexture(fixture.set, Seed, spec);
    spec.path = "/Game/Ignis/T_Second";
    spec.variant = 1;
    spec.adjustBrightness = 0.5f;
    auto second = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(first) && static_cast<bool>(second));
    REQUIRE(MakeTextureMaterial(fixture, 1));
    REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_First", first.Value()));
    REQUIRE(
        MakeTextureInstance(fixture, SecondInstanceId, "/Game/Ignis/MI_Second", second.Value()));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, SecondInstanceId));
    BakeExtractResult together;
    REQUIRE(fixture.Extract(together).IsOk());
    REQUIRE(together.status == BakeExtractStatus::Ok);
    BakeExtractOptions options = fixture.Options();
    options.textureWorkingBytes = 1;
    BakeExtractResult apart;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), options, apart, fixture.cache).IsOk());
    REQUIRE(apart.status == BakeExtractStatus::Ok);
    CHECK(RevisionOf(apart) == RevisionOf(together));
    // 두 텍스처의 밝기가 달라 두 표면도 다르다(같은 텍스처를 잘못 이은 것이 아니다).
    const Array<BakeMaterialSurface>& surfaces = apart.scene.materialSurfaces;
    const BakeSurfaceImage* albedos[2] = {};
    for (usize combo = 0; combo < apart.scene.materialCombos.Size(); ++combo) {
        const AssetId material = apart.scene.materialCombos[combo].material;
        if (material == FirstInstanceId || material == SecondInstanceId) {
            albedos[material == FirstInstanceId ? 0 : 1] = &surfaces[combo].channels.albedo;
        }
    }

    REQUIRE(albedos[0] != nullptr && albedos[1] != nullptr);
    REQUIRE(albedos[0]->values.Size() == albedos[1]->values.Size());
    bool differs = false;
    for (usize index = 0; index < albedos[0]->values.Size() && !differs; ++index) {
        differs = albedos[0]->values[index] != albedos[1]->values[index];
    }

    CHECK(differs);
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

// 표면 캐시 키의 텍스처 항목이다: 샘플러·빌드 설정·mip 하나만 남기기·원본 byte·합성 원본·저장된 mip
// 가운데 하나라도 바뀌면 그 텍스처를 쓰는 표면 하나만 다시 평가하고, 바뀌지 않으면 모두 적중한다.
TEST(BakeMaterialTextureExtract_NuggetKeys) {
    enum class Input : uint8 {
        Nothing,
        Filter,
        Brightness,
        OnlyFirstMip,
        SourceBytes,
        Composite,
        CompositeBytes,
        CookedMip,
    };
    constexpr float NewBrightness = 0.5f;
    const Input inputs[] = {Input::Nothing,        Input::Filter,      Input::Brightness,
                            Input::OnlyFirstMip,   Input::SourceBytes, Input::Composite,
                            Input::CompositeBytes, Input::CookedMip};
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    NuggetScene nuggets(fixture.env.allocator);
    REQUIRE(nuggets.ready);
    Allocator& allocator = fixture.env.allocator;
    const Array<LinearColor> texels = MakeTexels(allocator, 1);
    // 다른 값의 텍스처 byte다(크기는 같다).
    Array<LinearColor> changed(allocator);
    for (const LinearColor& texel : texels) {
        REQUIRE(changed.TryPushBack(LinearColor(texel.g, texel.r, texel.b, texel.a)).IsOk());
    }

    BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_Source", texels);
    auto source = MakeBakeTestTexture(fixture.set, Seed, spec);
    spec.path = "/Game/Ignis/T_Composite";
    spec.variant = 1;
    auto composite = MakeBakeTestTexture(fixture.set, Seed, spec);
    spec.path = "/Game/Ignis/T_Cooked";
    spec.variant = 2;
    spec.cooked = true;
    auto cooked = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(source && composite && cooked);
    REQUIRE(MakeTextureMaterial(fixture, 1));
    REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_First", source.Value()));
    REQUIRE(
        MakeTextureInstance(fixture, SecondInstanceId, "/Game/Ignis/MI_Second", cooked.Value()));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, SecondInstanceId));
    // id의 원본(또는 저장된 mip 0) byte를 changed로 바꾼다.
    const auto replaceBytes = [&](AssetId id) noexcept {
        Array<uint8> bytes(allocator);
        if (!ignis_test::detail::TextureBytes(changed.View(), graphics::PixelFormat::RGBA32Float,
                                              bytes)) {
            return false;
        }

        auto staged = fixture.set.StageBulk(id, Move(bytes));
        return staged && EditTexture(fixture, id, [&](Texture& texture) noexcept {
                   if (id == cooked.Value()) {
                       texture.platformData.mips[0].bulk = staged.Value();
                   } else {
                       texture.source.bulk = staged.Value();
                   }

                   return true;
               });
    };
    BakeExtractOptions options = fixture.Options();
    options.nuggets = nuggets.cache.Get();
    BakeExtractResult first;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), options, first, fixture.cache).IsOk());
    REQUIRE(first.status == BakeExtractStatus::Ok);
    CHECK(first.surfaceStats.cached == 0);
    for (const Input input : inputs) {
        bool edited = true;
        switch (input) {
        case Input::Nothing:
            break;
        case Input::SourceBytes:
            edited = replaceBytes(source.Value());
            break;
        case Input::CompositeBytes:
            edited = replaceBytes(composite.Value());
            break;
        case Input::CookedMip:
            edited = replaceBytes(cooked.Value());
            break;
        default:
            edited = EditTexture(fixture, source.Value(), [&](Texture& texture) noexcept {
                if (input == Input::Filter) {
                    texture.filter = TextureFilter::Nearest;
                } else if (input == Input::Brightness) {
                    texture.adjustBrightness = NewBrightness;
                } else if (input == Input::OnlyFirstMip) {
                    texture.mipLoadOptions = TextureMipLoadOptions::OnlyFirstMip;
                } else {
                    const ObjectHandle self = RepresentativeOf(fixture, source.Value());
                    const ObjectHandle other = RepresentativeOf(fixture, composite.Value());
                    texture.compositeTextureMode = TextureCompositeMode::NormalRoughnessToRed;
                    return fixture.set.Registry()
                        .SetReference(fixture.set.Access(), self, texture.compositeTexture, other)
                        .IsOk();
                }

                return true;
            });
            break;
        }

        REQUIRE(edited);
        BakeExtractResult cached;
        REQUIRE(ExtractBothWays(fixture.GetWorld(), options, cached, fixture.cache).IsOk());
        PrintDiagnostics(cached);
        REQUIRE(cached.status == BakeExtractStatus::Ok);
        const uint32 evaluated = cached.surfaceStats.surfaces - cached.surfaceStats.cached;
        const uint32 expected = input == Input::Nothing ? 0 : 1;
        if (evaluated != expected) {
            printf("  input %u: %u evaluated, expected %u\n", static_cast<unsigned>(input),
                   evaluated, expected);
        }

        CHECK(evaluated == expected);
        BakeExtractResult plain;
        REQUIRE(fixture.Extract(plain).IsOk());
        CHECK(RevisionOf(cached) == RevisionOf(plain));
    }
}

// 보관(14.20.9절): 덮어쓴 텍스처나 그 합성 텍스처를 고치면 그 텍스처의 검사만 다시 한다. 그래프가
// 가리키는 기본 텍스처와 부모를 고치면 그것을 쓰는 조합을 다시 준비한다.
TEST(BakeMaterialTextureExtract_KeepsUnchanged) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    AssetId textures[3];
    const StringView paths[] = {"/Game/Ignis/T_First", "/Game/Ignis/T_Second",
                                "/Game/Ignis/T_Composite"};
    for (uint32 index = 0; index < 3; ++index) {
        BakeTestTextureSpec spec = PlaneSpec(paths[index], texels);
        spec.variant = index;
        auto made = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        textures[index] = made.Value();
    }

    const AssetId composite = textures[2];
    REQUIRE(EditTexture(fixture, textures[0], [&](Texture& texture) noexcept {
        texture.compositeTextureMode = TextureCompositeMode::NormalRoughnessToRed;
        return fixture.set.Registry()
            .SetReference(fixture.set.Access(), RepresentativeOf(fixture, textures[0]),
                          texture.compositeTexture, RepresentativeOf(fixture, composite))
            .IsOk();
    }));
    REQUIRE(MakeTextureMaterial(fixture, 1));
    REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_First", textures[0]));
    REQUIRE(MakeTextureInstance(fixture, SecondInstanceId, "/Game/Ignis/MI_Second", textures[1]));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, SecondInstanceId));
    const auto remakes = [&](const bake_extract::ExtractMadeCounts& expected) noexcept {
        return RemakesOnly(fixture.GetWorld(), fixture.Options(), fixture.cache, expected);
    };
    const auto darken = [&](AssetId texture) noexcept {
        return EditTexture(fixture, texture, [](Texture& value) noexcept {
            value.adjustBrightness *= 0.5f;
            return true;
        });
    };
    BakeExtractResult first;
    REQUIRE(MatchesFresh(fixture.GetWorld(), fixture.Options(), fixture.cache, first));
    REQUIRE(first.status == BakeExtractStatus::Ok);
    CHECK(fixture.cache.made.materialTextures == 2);
    CHECK(remakes({}));
    REQUIRE(darken(textures[1]));
    CHECK(remakes({.materialTextures = 1}));
    REQUIRE(darken(composite));
    CHECK(remakes({.materialTextures = 1}));
    // 두 인스턴스의 부모가 읽는 기본 텍스처다. 굽기는 덮어쓴 것만 읽는다.
    REQUIRE(fixture.set.MarkDirty(DefaultTextureId).IsOk());
    CHECK(remakes({.materials = 2}));
    REQUIRE(fixture.set.MarkDirty(RootId).IsOk());
    CHECK(remakes({.materials = 2}));
    REQUIRE(UseMaterial(fixture, CornellPart::Ceiling, FirstInstanceId));
    CHECK(remakes({}));
}

// 인스턴스가 덮어쓴 텍스처의 파일이 읽는 사이나 취소한 뒤에 사라져도 다음 추출은 처음부터 한 것과
// 같다. 다시 연 인스턴스의 덮어쓴 값은 비어 부모의 텍스처를 쓴다.
TEST(BakeMaterialTextureExtract_VanishedOverrides) {
    using ignis_extract_test::BeforeExtractItem;
    using ignis_extract_test::ExtractInBackground;
    constexpr StringView LostName = "T_Lost";
    ignis_extract_test::SavedAssetFixture saved("ignis-override");
    REQUIRE(saved.ready);
    Fixture& fixture = saved.fixture;
    REQUIRE(fixture.Build());
    const Array<LinearColor> texels = MakeTexels(fixture.env.allocator, 1);
    const BakeTestTextureSpec spec = PlaneSpec("/Game/Ignis/T_Lost", texels);
    auto made = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(made));
    const AssetId texture = made.Value();
    REQUIRE(MakeTextureMaterial(fixture, 1));
    REQUIRE(MakeTextureInstance(fixture, FirstInstanceId, "/Game/Ignis/MI_Lost", texture));
    const AssetId assets[] = {FirstInstanceId, RootId, DefaultTextureId, texture};
    REQUIRE(saved.Store(assets));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, FirstInstanceId));
    World& world = fixture.GetWorld();
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    for (const bool cancels : {false, true}) {
        uint32 stopped = 0;
        bool isDone = false;
        for (usize stopAt = 0; !isDone; ++stopAt) {
            BakeExtractCache cache;
            options.cache = &cache;
            BakeExtractResult result;
            if (!cancels) {
                REQUIRE(ExtractBakeScene(world, options, result).IsOk());
                REQUIRE(result.status == BakeExtractStatus::Ok);
                // 고쳐서 텍스처의 검사만 버리게 한다. 인스턴스는 남는다.
                REQUIRE(EditTexture(fixture, texture, [&](Texture& value) noexcept {
                    value.adjustBrightness = 1.0f + static_cast<float>(stopAt);
                    return true;
                }));
                REQUIRE(saved.Store({&texture, 1}));
            }

            isDone = true;
            const auto extracted = ExtractInBackground(
                world, options, result,
                BeforeExtractItem::CreateLambda(
                    [&](usize item, bake_extract::ExtractGameLane& lane) noexcept {
                        if (item != stopAt) {
                            return;
                        }

                        isDone = false;
                        if (cancels) {
                            lane.Close();
                        } else {
                            CHECK(saved.RemoveFile(LostName));
                        }
                    }));
            if (!extracted) {
                ++stopped;
                CHECK(extracted.Error() == (cancels ? ErrorCode::Cancelled : ErrorCode::NotReady));
                CHECK(result.diagnostics.IsEmpty());
            }

            REQUIRE(((!cancels && !isDone) || saved.RemoveFile(LostName)));
            BakeExtractResult next;
            CHECK(MatchesFresh(world, options, cache, next));
            // 끝까지 갔으면 읽기 시작하기 전에 사라진 것이다.
            CHECK((!extracted || isDone || SameExtraction(result, next)));
            REQUIRE(saved.RestoreFile(LostName));
        }

        CHECK(stopped > 0);
    }
}

} // namespace bake_material_texture_extract_tests_file
