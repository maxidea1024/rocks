#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Material/MaterialModule.h>
#include <MaterialCompiler/MaterialTextureSamplerType.h>
#include <MaterialCook/MaterialTextureKind.h>
#include <MaterialCook/ReadMaterialTextureFacts.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// render target 에셋이 머티리얼의 텍스처가 되는 규칙이다(Docs/Design/RenderTargetTexture 4.4절):
// 차원이 같은 종류, 자기 필드의 주소 모드, 형식이 정하는 sRGB와 샘플러 종류, 정수 형식 표시.
using namespace rocks;
namespace material_render_target_facts_tests_file {

namespace {

constexpr uint64 TargetIdValue = 0xa10;

struct FactsBench {
    // T를 만들어 fill로 채우고 사실을 읽는다. 실패하면 거짓이다.
    template <class T, class Fill>
    bool Read(Fill&& fill, material::MaterialTextureFacts& facts) noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const AssetId id = asset_test::FixedId(TargetIdValue);
        auto package = NewPackage(registry, access, id, PackageKind::Editor);
        if (!package) {
            return false;
        }

        const ObjectHandle object =
            asset_test::Make<T>(registry, GeneratedType<T>::Id(), package.Value().Handle(), "");
        if (object.IsNull() || !asset_test::WithBorrow<T>(registry, object, [&](T& value) noexcept {
                fill(value);
                return true;
            })) {
            return false;
        }

        auto read = ReadMaterialTextureFacts(registry, access, id.value, object, facts);
        return read && read.Value() && facts.asset == id.value;
    }

    asset_test::AssetEnv env;
};

} // namespace

TEST(MaterialCook_RenderTargetFactsOfEachClass) {
    FactsBench bench;
    REQUIRE(bench.env.Ready() && RegisterMaterialTypes(bench.env.modules));
    material::MaterialTextureFacts facts;
    REQUIRE(bench.Read<RenderTargetTexture2D>(
        [](RenderTargetTexture2D& value) noexcept {
            value.addressX = TextureAddress::Clamp;
            value.addressY = TextureAddress::Mirror;
        },
        facts));
    CHECK(facts.kind == material::IrTextureKind::Texture2D);
    CHECK(facts.address[0] == TextureAddress::Clamp && facts.address[1] == TextureAddress::Mirror);
    CHECK(facts.lodGroup == TextureGroup::RenderTarget && !facts.virtualTexture);

    REQUIRE(bench.Read<RenderTargetTexture2DArray>(
        [](RenderTargetTexture2DArray& value) noexcept { value.addressY = TextureAddress::Clamp; },
        facts));
    CHECK(facts.kind == material::IrTextureKind::Texture2DArray);
    CHECK(facts.address[0] == TextureAddress::Wrap && facts.address[1] == TextureAddress::Clamp);
    CHECK(facts.address[2] == TextureAddress::Clamp);

    REQUIRE(bench.Read<RenderTargetTextureCube>([](RenderTargetTextureCube&) noexcept {}, facts));
    CHECK(facts.kind == material::IrTextureKind::TextureCube);
    REQUIRE(
        bench.Read<RenderTargetVolumeTexture>([](RenderTargetVolumeTexture&) noexcept {}, facts));
    CHECK(facts.kind == material::IrTextureKind::Texture3D);
    for (TextureAddress address : facts.address) {
        CHECK(address == TextureAddress::Clamp);
    }
}

// 편집 중에는 srgb 필드가 형식과 다를 수 있다. 형식이 이긴다.
TEST(MaterialCook_RenderTargetFactsFollowTheFormat) {
    FactsBench bench;
    REQUIRE(bench.env.Ready() && RegisterMaterialTypes(bench.env.modules));
    struct Expected {
        RenderTargetTextureFormat format;
        uint8 storedSrgb;
        material::SamplerType sampler;
        bool integer;
    };
    const Expected cases[] = {
        {RenderTargetTextureFormat::RGBA8Srgb, 0, material::SamplerType::Color, false},
        {RenderTargetTextureFormat::RGBA8, 1, material::SamplerType::LinearColor, false},
        {RenderTargetTextureFormat::RGBA16Float, 1, material::SamplerType::LinearColor, false},
        {RenderTargetTextureFormat::R32Sint, 0, material::SamplerType::LinearColor, true},
        {RenderTargetTextureFormat::R32Uint, 0, material::SamplerType::LinearColor, true}};
    for (const Expected& expected : cases) {
        material::MaterialTextureFacts facts;
        REQUIRE(bench.Read<RenderTargetTexture2D>(
            [&expected](RenderTargetTexture2D& value) noexcept {
                value.targetFormat = expected.format;
                value.srgb = expected.storedSrgb;
            },
            facts));
        CHECK(MaterialTextureSamplerType(facts) == expected.sampler);
        CHECK(facts.integerFormat == expected.integer);
    }

    // 보통 텍스처는 정수 형식이 아니다.
    material::MaterialTextureFacts plain;
    REQUIRE(bench.Read<Texture2D>([](Texture2D&) noexcept {}, plain));
    CHECK(!plain.integerFormat && plain.kind == material::IrTextureKind::Texture2D);
}

} // namespace material_render_target_facts_tests_file
