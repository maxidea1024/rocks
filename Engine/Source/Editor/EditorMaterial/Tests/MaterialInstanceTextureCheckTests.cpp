#include "../Private/Instances/MaterialInstanceTextureCheck.h"
#include "MaterialInstanceTestBench.h"

#include <Base/Compiler.h>
#include <Localization/TextContext.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>

// 인스턴스의 텍스처 검사 시험이다(Docs/Design/MaterialEditor 15.5c절): 종류, 가상 텍스처, 샘플러
// 종류, sRGB, 쓸 수 없는 에셋의 까닭과 그 차례, 볼 것이 없는 줄, 따라갈 에셋.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

using editor::MaterialTextureFinding;
using editor::MaterialTextureProblem;
using material::IrTextureKind;
using material::SamplerType;

constexpr uint64 CubeTextureId = 4710;
constexpr Guid BumpParameter{0x4d49, 20};
constexpr Guid StreamedParameter{0x4d49, 21};
constexpr Guid BareParameter{0x4d49, 22};
constexpr Guid HeightParameter{0x4d49, 23};

// Bump는 Normal로, Streamed는 가상 텍스처로, Height는 Data로 읽고 Bare는 처음 텍스처가 없다.
struct TextureCheckBench : MaterialInstanceBench {
    TextureCheckBench() noexcept {
        ok = ok && MakeAsset<TextureCube>("T_Cube", CubeTextureId) &&
             WithBorrow<Material>(
                 set->Registry(), RepresentativeOf(*set, BaseMaterialId),
                 [&](Material& material) noexcept {
                     return AddTexture(material, "Bump", BumpParameter, SamplerType::Normal) &&
                            AddTexture(material, "Streamed", StreamedParameter,
                                       SamplerType::VirtualColor) &&
                            AddTexture(material, "Height", HeightParameter, SamplerType::Data) &&
                            AddParameter(material, "Material.TextureSampleParameter2D", "Bare",
                                         BareParameter,
                                         [](NodePropertyWriter&) noexcept { return true; });
                 }) &&
             Start();
    }

    bool AddTexture(Material& material, StringView name, Guid id, SamplerType sampler) noexcept {
        return AddParameter(material, "Material.TextureSampleParameter2D", name, id,
                            [&](NodePropertyWriter& out) noexcept {
                                return WriteTexture(out, OldTextureId) &&
                                       out.WriteEnum("samplerType", sampler).IsOk();
                            });
    }

    // name 줄을 덮고 texture를 넣는다.
    bool Give(StringView name, uint64 texture) noexcept {
        const usize row = RowOf(name);
        const bool given =
            row != IndexNone && Override(row, true) &&
            Set(instances->RowObject(row), "texture.assetId", Asset(texture)).IsSuccess();
        instances->Flush();
        return given;
    }

    // T_New의 설정을 바꾼다.
    template <typename Change>
    bool WithNewTexture(Change&& change) noexcept {
        return WithBorrow<Texture2D>(set->Registry(), RepresentativeOf(*set, NewTextureId),
                                     [&](Texture2D& texture) noexcept {
                                         change(texture);
                                         return true;
                                     });
    }

    bool Configure(TextureCompressionSettings compression, bool srgb,
                   bool virtualTexture = false) noexcept {
        return WithNewTexture([&](Texture2D& texture) noexcept {
            texture.compressionSettings = compression;
            texture.srgb = srgb ? 1 : 0;
            texture.virtualTextureStreaming = virtualTexture ? 1 : 0;
        });
    }

    MaterialTextureFinding Check(StringView name) noexcept {
        used.Clear();
        const usize row = RowOf(name);
        CHECK(row != IndexNone);
        if (row == IndexNone) {
            return {};
        }

        auto found = editor::CheckMaterialInstanceTexture(*set, catalog.Catalog(),
                                                          instances->Rows()[row], used);
        CHECK(found);
        return found ? found.Value() : MaterialTextureFinding{};
    }

    Array<AssetId> used{env.allocator};
};

bool Describes(const MaterialTextureFinding& finding, StringView expected) noexcept {
    auto shown =
        ResolveText(editor::DescribeMaterialTextureFinding(finding), TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

} // namespace

// 텍스처 칸이 아니면 읽지 않는다. 처음 텍스처 그대로면 볼 것이 없고 그 텍스처만 따라간다.
TEST(MaterialInstanceTextureCheck_NothingToSay) {
    TextureCheckBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.Check("Gloss") == MaterialTextureFinding{});
    CHECK(bench.used.IsEmpty());
    CHECK(bench.Check("Albedo") == MaterialTextureFinding{});
    REQUIRE(bench.used.Size() == 1);
    CHECK(bench.used[0] == FixedId(OldTextureId));
    CHECK(!editor::DescribeMaterialTextureFinding({}).IsValid());

    // 빈 텍스처는 노드가 기본값으로 읽는다.
    CHECK(bench.Check("Bare") == MaterialTextureFinding{});
    CHECK(bench.used.IsEmpty());

    REQUIRE(bench.Give("Albedo", NewTextureId));
    CHECK(bench.Check("Albedo") == MaterialTextureFinding{});
    REQUIRE(bench.used.Size() == 2);
    CHECK(bench.used[0] == FixedId(NewTextureId) && bench.used[1] == FixedId(OldTextureId));
}

// 셰이더는 처음 텍스처의 종류로 지어진다. 처음 텍스처가 없으면 종류를 견주지 않는다.
TEST(MaterialInstanceTextureCheck_WrongKind) {
    TextureCheckBench bench;
    REQUIRE(bench.ok && bench.Give("Albedo", CubeTextureId));
    const MaterialTextureFinding found = bench.Check("Albedo");
    CHECK(found.problem == MaterialTextureProblem::WrongKind && found.IsError());
    CHECK(found.kind == IrTextureKind::TextureCube && found.neededKind == IrTextureKind::Texture2D);
    CHECK(
        Describes(found, "This parameter needs a Texture 2D, but the texture is a Texture Cube."));

    REQUIRE(bench.Give("Bare", CubeTextureId));
    CHECK(bench.Check("Bare").problem != MaterialTextureProblem::WrongKind);
}

// 가상 텍스처를 읽는 노드와 보통 텍스처는 서로 맞지 않는다. 샘플러 종류보다 먼저 알린다.
TEST(MaterialInstanceTextureCheck_VirtualTextures) {
    TextureCheckBench bench;
    REQUIRE(bench.ok);
    const MaterialTextureFinding plain = bench.Check("Streamed");
    CHECK(plain.problem == MaterialTextureProblem::NeedsVirtual && plain.IsError());
    CHECK(Describes(plain, "This parameter needs a texture with Virtual Texture Streaming on."));

    REQUIRE(bench.Configure(TextureCompressionSettings::Default, true, true));
    REQUIRE(bench.Give("Streamed", NewTextureId) && bench.Give("Albedo", NewTextureId));
    CHECK(bench.Check("Streamed") == MaterialTextureFinding{});
    const MaterialTextureFinding streamed = bench.Check("Albedo");
    CHECK(streamed.problem == MaterialTextureProblem::NeedsNonVirtual && streamed.IsError());
    CHECK(
        Describes(streamed, "This parameter needs a texture with Virtual Texture Streaming off."));
}

// Data는 가상 텍스처와 보통 텍스처를 가리지 않는다. 가상 텍스처를 읽는 노드에 Data 텍스처를 주면
// 가상 텍스처가 아니라 종류가 틀린 것이다.
TEST(MaterialInstanceTextureCheck_VirtualDataTextures) {
    TextureCheckBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.WithNewTexture([](Texture2D& texture) noexcept {
        texture.lodGroup = TextureGroup::EightBitData;
        texture.srgb = 0;
        texture.virtualTextureStreaming = 1;
    }));
    REQUIRE(bench.Give("Height", NewTextureId) && bench.Give("Streamed", NewTextureId));
    CHECK(bench.Check("Height") == MaterialTextureFinding{});
    const MaterialTextureFinding found = bench.Check("Streamed");
    CHECK(found.problem == MaterialTextureProblem::SamplerType);
    CHECK(found.textureSampler == SamplerType::Data);
}

// 머티리얼이 읽을 수 없는 에셋이나 없는 에셋이면 오류다.
TEST(MaterialInstanceTextureCheck_Unusable) {
    TextureCheckBench bench;
    REQUIRE(bench.ok);
    const usize row = bench.RowOf("Albedo");
    REQUIRE(row != IndexNone);
    const editor::MaterialInstanceRow& albedo = bench.instances->Rows()[row];
    editor::MaterialInstanceRow broken(bench.env.allocator);
    broken.cell = albedo.cell;
    broken.parameter.nodeType = albedo.parameter.nodeType;
    REQUIRE(broken.parameter.properties.TryAppend(albedo.parameter.properties.View()));
    broken.own.value.asset = AssetId{Guid{0x4d49, 99}}.value;
    bench.used.Clear();
    const auto found = editor::CheckMaterialInstanceTexture(*bench.set, bench.catalog.Catalog(),
                                                            broken, bench.used);
    REQUIRE(found);
    CHECK(found.Value().problem == MaterialTextureProblem::Unusable && found.Value().IsError());
    // 나중에 생기면 다시 본다.
    CHECK(bench.used.Contains(AssetId{broken.own.value.asset}));
    CHECK(Describes(found.Value(), "This texture is missing or cannot be used in a material."));
}

// 텍스처의 압축과 sRGB가 정한 종류가 노드의 것과 다르면 경고다.
TEST(MaterialInstanceTextureCheck_SamplerTypes) {
    TextureCheckBench bench;
    REQUIRE(bench.ok && bench.Give("Albedo", NewTextureId));
    REQUIRE(bench.Configure(TextureCompressionSettings::Normalmap, false));
    MaterialTextureFinding found = bench.Check("Albedo");
    CHECK(found.problem == MaterialTextureProblem::SamplerType && !found.IsError());
    CHECK(found.sampler == SamplerType::Color && found.textureSampler == SamplerType::Normal);
    CHECK(Describes(found, "The material samples this texture as Color, but its settings are for "
                           "Normal."));

    REQUIRE(bench.Configure(TextureCompressionSettings::Default, false));
    found = bench.Check("Albedo");
    CHECK(found.problem == MaterialTextureProblem::SamplerType);
    CHECK(found.textureSampler == SamplerType::LinearColor);
}

// 노멀 맵으로 읽는데 sRGB가 켜져 있으면 끄라고 한다.
TEST(MaterialInstanceTextureCheck_Srgb) {
    TextureCheckBench bench;
    REQUIRE(bench.ok && bench.Give("Bump", NewTextureId));
    REQUIRE(bench.Configure(TextureCompressionSettings::Normalmap, true));
    const MaterialTextureFinding found = bench.Check("Bump");
    CHECK(found.problem == MaterialTextureProblem::Srgb && !found.IsError());
    CHECK(Describes(found, "Turn off sRGB in this texture to sample it as Normal."));

    REQUIRE(bench.Configure(TextureCompressionSettings::Normalmap, false));
    CHECK(bench.Check("Bump") == MaterialTextureFinding{});
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
