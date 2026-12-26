#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>

// render target 에셋 타입 시험이다(Docs/Design/RenderTargetTexture.ko.md 4장): 등록 형태와 기본값,
// 형식 번호(UE 순서)와 픽셀 형식, 만들 수 없는 값의 까닭, mip 수, 같은 GPU 텍스처 판정, 편집 값
// 정리, 그래프 왕복(에디터·쿠킹 정책).
using namespace rocks;
namespace render_target_texture_tests_file {

using graphics::PixelFormat;

namespace {

struct RenderTargetFixture {
    RenderTargetFixture() noexcept : types(allocator), registration(types, allocator) {
        REQUIRE(RegisterTextureTypes(registration));
    }

    ~RenderTargetFixture() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
};

RenderTargetTextureDesc DescOf(TextureDimension dimension, uint32 x, uint32 y, uint32 z = 1,
                               uint32 slices = 1) noexcept {
    RenderTargetTextureDesc desc;
    desc.dimension = dimension;
    desc.sizeX = x;
    desc.sizeY = y;
    desc.sizeZ = z;
    desc.slices = slices;
    return desc;
}

} // namespace

TEST(RenderTargetTexture_RegistrationAndDefaults) {
    RenderTargetFixture fixture;
    auto base = fixture.types.Acquire(TypeIdOf<RenderTargetTexture>());
    REQUIRE(base);
    CHECK(HasFlag(base.Value().Schema().flags, TypeFlags::Abstract));
    CHECK(base.Value().IsA(TypeIdOf<Texture>()));

    struct Row {
        TypeId type;
        TextureDimension dimension;
    };
    const Row rows[] = {
        {TypeIdOf<RenderTargetTexture2D>(), TextureDimension::Texture2D},
        {TypeIdOf<RenderTargetTexture2DArray>(), TextureDimension::Texture2DArray},
        {TypeIdOf<RenderTargetTextureCube>(), TextureDimension::TextureCube},
        {TypeIdOf<RenderTargetVolumeTexture>(), TextureDimension::Volume},
    };
    ObjectRegistry objects(fixture.allocator, fixture.types, {0x5254, 1});
    const ObjectAccessContext access = objects.OwnerAccess();
    for (const Row& row : rows) {
        auto lease = fixture.types.Acquire(row.type);
        REQUIRE(lease);
        CHECK(!HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract));
        CHECK(lease.Value().IsA(TypeIdOf<RenderTargetTexture>()));
        TextureDimension dimension = TextureDimension::TextureCubeArray;
        CHECK(RenderTargetDimensionOf(lease.Value(), dimension) && dimension == row.dimension);

        auto created = objects.NewObject<RenderTargetTexture>(access, row.type);
        REQUIRE(created);
        auto borrowed = objects.Resolve<RenderTargetTexture>(access, created.Value().Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        const RenderTargetTexture& texture = *value.Value();
        CHECK(texture.lodGroup == TextureGroup::RenderTarget && texture.neverStream == 1);
        CHECK(texture.srgb == 0);
        const RenderTargetTextureDesc desc = ReadRenderTargetDesc(texture, row.dimension);
        CHECK(desc.dimension == row.dimension);
        CHECK(desc.sizeX == 1 && desc.sizeY == 1 && desc.sizeZ == 1 && desc.slices == 1);
        CHECK(desc.format == RenderTargetTextureFormat::RGBA16Float);
        CHECK(desc.clearColor == LinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        CHECK(!desc.supportsStorage && !desc.autoGenerateMips);
        CHECK(desc.mipsFilter == TextureFilter::Default);
        CHECK(CheckRenderTargetDesc(desc) == RenderTargetTextureIssue::None);
    }

    // render target이 아닌 타입은 거짓이고 dimension을 건드리지 않는다.
    const TypeId others[] = {TypeIdOf<Texture2D>(), TypeIdOf<VolumeTexture>(),
                             TypeIdOf<RenderTargetTexture>()};
    for (TypeId type : others) {
        auto lease = fixture.types.Acquire(type);
        REQUIRE(lease);
        TextureDimension dimension = TextureDimension::TextureCubeArray;
        CHECK(!RenderTargetDimensionOf(lease.Value(), dimension));
        CHECK(dimension == TextureDimension::TextureCubeArray);
    }

    CHECK(objects.Shutdown(access));
}

// 번호 0–10은 UE ETextureRenderTargetFormat과 같다(저장한 값이 바뀌지 않게 고정한다).
TEST(RenderTargetTexture_Formats) {
    struct Row {
        RenderTargetTextureFormat format;
        uint32 number;
        PixelFormat pixel;
        bool integer;
    };
    const Row rows[] = {
        {RenderTargetTextureFormat::R8, 0, PixelFormat::R8Unorm, false},
        {RenderTargetTextureFormat::RG8, 1, PixelFormat::RG8Unorm, false},
        {RenderTargetTextureFormat::RGBA8, 2, PixelFormat::RGBA8Unorm, false},
        {RenderTargetTextureFormat::RGBA8Srgb, 3, PixelFormat::RGBA8UnormSrgb, false},
        {RenderTargetTextureFormat::R16Float, 4, PixelFormat::R16Float, false},
        {RenderTargetTextureFormat::RG16Float, 5, PixelFormat::RG16Float, false},
        {RenderTargetTextureFormat::RGBA16Float, 6, PixelFormat::RGBA16Float, false},
        {RenderTargetTextureFormat::R32Float, 7, PixelFormat::R32Float, false},
        {RenderTargetTextureFormat::RG32Float, 8, PixelFormat::RG32Float, false},
        {RenderTargetTextureFormat::RGBA32Float, 9, PixelFormat::RGBA32Float, false},
        {RenderTargetTextureFormat::RGB10A2, 10, PixelFormat::RGB10A2Unorm, false},
        {RenderTargetTextureFormat::R32Sint, 11, PixelFormat::R32Sint, true},
        {RenderTargetTextureFormat::R32Uint, 12, PixelFormat::R32Uint, true},
    };
    for (const Row& row : rows) {
        CHECK(static_cast<uint32>(row.format) == row.number);
        CHECK(RenderTargetPixelFormat(row.format) == row.pixel);
        CHECK(IsIntegerRenderTargetFormat(row.format) == row.integer);
    }

    CHECK(RenderTargetPixelFormat(static_cast<RenderTargetTextureFormat>(13)) ==
          PixelFormat::Unknown);
}

TEST(RenderTargetTexture_CheckDesc) {
    using Issue = RenderTargetTextureIssue;
    struct Row {
        RenderTargetTextureDesc desc;
        Issue expected;
    };
    const Row sizes[] = {
        {DescOf(TextureDimension::Texture2D, 16384, 16384), Issue::None},
        {DescOf(TextureDimension::Texture2D, 16385, 1), Issue::Size},
        {DescOf(TextureDimension::Texture2D, 1, 16385), Issue::Size},
        {DescOf(TextureDimension::Texture2D, 0, 1), Issue::Size},
        {DescOf(TextureDimension::Texture2D, 1, 0), Issue::Size},
        {DescOf(TextureDimension::Texture2D, 4, 4, 2), Issue::Size},
        {DescOf(TextureDimension::Texture2D, 4, 4, 1, 2), Issue::Size},
        {DescOf(TextureDimension::Texture2DArray, 4, 8, 1, 2048), Issue::None},
        {DescOf(TextureDimension::Texture2DArray, 4, 8, 1, 2049), Issue::Size},
        {DescOf(TextureDimension::Texture2DArray, 4, 8, 1, 0), Issue::Size},
        {DescOf(TextureDimension::Texture2DArray, 4, 8, 2, 1), Issue::Size},
        {DescOf(TextureDimension::TextureCube, 64, 64), Issue::None},
        {DescOf(TextureDimension::TextureCube, 64, 32), Issue::Size},
        {DescOf(TextureDimension::TextureCube, 64, 64, 1, 6), Issue::Size},
        {DescOf(TextureDimension::TextureCube, 64, 64, 2), Issue::Size},
        {DescOf(TextureDimension::Volume, 2048, 2048, 2048), Issue::None},
        {DescOf(TextureDimension::Volume, 2049, 1, 1), Issue::Size},
        {DescOf(TextureDimension::Volume, 1, 2049, 1), Issue::Size},
        {DescOf(TextureDimension::Volume, 1, 1, 2049), Issue::Size},
        {DescOf(TextureDimension::Volume, 1, 1, 0), Issue::Size},
        {DescOf(TextureDimension::Volume, 1, 1, 1, 2), Issue::Size},
        {DescOf(TextureDimension::TextureCubeArray, 4, 4), Issue::Size},
    };
    for (const Row& row : sizes) {
        CHECK(CheckRenderTargetDesc(row.desc) == row.expected);
    }

    RenderTargetTextureDesc desc = DescOf(TextureDimension::Texture2D, 4, 4);
    desc.format = static_cast<RenderTargetTextureFormat>(13);
    CHECK(CheckRenderTargetDesc(desc) == Issue::Value);
    desc.format = RenderTargetTextureFormat::RGBA8;
    desc.mipsFilter = static_cast<TextureFilter>(200);
    CHECK(CheckRenderTargetDesc(desc) == Issue::Value);

    desc.mipsFilter = TextureFilter::Default;
    desc.format = RenderTargetTextureFormat::RGBA8Srgb;
    desc.autoGenerateMips = true;
    CHECK(CheckRenderTargetDesc(desc) == Issue::None);
    desc.supportsStorage = true;
    CHECK(CheckRenderTargetDesc(desc) == Issue::SrgbStorage);

    const RenderTargetTextureFormat integers[] = {RenderTargetTextureFormat::R32Sint,
                                                  RenderTargetTextureFormat::R32Uint};
    for (const RenderTargetTextureFormat format : integers) {
        desc.format = format;
        desc.autoGenerateMips = true;
        CHECK(CheckRenderTargetDesc(desc) == Issue::IntegerMips);
        desc.autoGenerateMips = false;
        CHECK(CheckRenderTargetDesc(desc) == Issue::None);
    }

    // 까닭이 여럿이면 앞의 것이다.
    desc.format = RenderTargetTextureFormat::RGBA8Srgb;
    desc.sizeX = 0;
    CHECK(CheckRenderTargetDesc(desc) == Issue::Size);

    CHECK(StringView(RenderTargetTextureIssueName(Issue::None)) == "None");
    CHECK(StringView(RenderTargetTextureIssueName(Issue::Size)) == "Size");
    CHECK(StringView(RenderTargetTextureIssueName(Issue::Value)) == "Value");
    CHECK(StringView(RenderTargetTextureIssueName(Issue::SrgbStorage)) == "SrgbStorage");
    CHECK(StringView(RenderTargetTextureIssueName(Issue::IntegerMips)) == "IntegerMips");
}

TEST(RenderTargetTexture_MipCountAndStorage) {
    RenderTargetTextureDesc desc = DescOf(TextureDimension::Texture2D, 1024, 16);
    CHECK(RenderTargetMipCount(desc) == 1);
    desc.autoGenerateMips = true;
    CHECK(RenderTargetMipCount(desc) == 11);
    desc.sizeX = 1023;
    CHECK(RenderTargetMipCount(desc) == 10);
    desc.sizeX = 1;
    CHECK(RenderTargetMipCount(desc) == 5);
    desc.sizeY = 1;
    CHECK(RenderTargetMipCount(desc) == 1);
    // volume은 깊이도 보고, 배열은 층을 보지 않는다.
    desc = DescOf(TextureDimension::Volume, 4, 4, 64);
    desc.autoGenerateMips = true;
    CHECK(RenderTargetMipCount(desc) == 7);
    desc = DescOf(TextureDimension::Texture2DArray, 4, 4, 1, 64);
    desc.autoGenerateMips = true;
    CHECK(RenderTargetMipCount(desc) == 3);

    const RenderTargetTextureDesc base = DescOf(TextureDimension::Texture2D, 64, 32);
    CHECK(SameRenderTargetStorage(base, base));
    const auto same = [&](auto&& edit) noexcept {
        RenderTargetTextureDesc other = base;
        edit(other);
        return SameRenderTargetStorage(base, other) && SameRenderTargetStorage(other, base);
    };
    // 내용을 그대로 둘 수 있는 변경이다.
    CHECK(same([](auto& d) noexcept { d.clearColor = LinearColor(1.0f, 0.0f, 0.0f, 1.0f); }));
    CHECK(same([](auto& d) noexcept { d.mipsFilter = TextureFilter::Nearest; }));
    CHECK(same([](auto& d) noexcept { d.sampler.addressU = TextureAddress::Mirror; }));
    CHECK(!same([](auto& d) noexcept { d.dimension = TextureDimension::Texture2DArray; }));
    CHECK(!same([](auto& d) noexcept { d.sizeX = 65; }));
    CHECK(!same([](auto& d) noexcept { d.sizeY = 33; }));
    CHECK(!same([](auto& d) noexcept { d.sizeZ = 2; }));
    CHECK(!same([](auto& d) noexcept { d.slices = 2; }));
    CHECK(!same([](auto& d) noexcept { d.format = RenderTargetTextureFormat::RGBA8; }));
    CHECK(!same([](auto& d) noexcept { d.supportsStorage = true; }));
    CHECK(!same([](auto& d) noexcept { d.autoGenerateMips = true; }));
    // 1×1은 자동 mip을 켜도 mip이 하나라 같은 텍스처다.
    RenderTargetTextureDesc one = DescOf(TextureDimension::Texture2D, 1, 1);
    RenderTargetTextureDesc oneMips = one;
    oneMips.autoGenerateMips = true;
    CHECK(SameRenderTargetStorage(one, oneMips));
}

TEST(RenderTargetTexture_Bytes) {
    RenderTargetTextureDesc desc = DescOf(TextureDimension::Texture2D, 4, 2);
    CHECK(RenderTargetBytes(desc) == 4 * 2 * 8);
    desc.format = RenderTargetTextureFormat::R8;
    desc.autoGenerateMips = true;
    // 4×2, 2×1, 1×1이다.
    CHECK(RenderTargetBytes(desc) == 8 + 2 + 1);

    desc = DescOf(TextureDimension::Texture2DArray, 4, 4, 1, 3);
    desc.format = RenderTargetTextureFormat::RGBA8;
    CHECK(RenderTargetBytes(desc) == 4 * 4 * 4 * 3);
    desc = DescOf(TextureDimension::TextureCube, 4, 4);
    desc.format = RenderTargetTextureFormat::RGBA8;
    CHECK(RenderTargetBytes(desc) == 4 * 4 * 4 * 6);
    desc = DescOf(TextureDimension::Volume, 4, 4, 5);
    desc.format = RenderTargetTextureFormat::R32Uint;
    CHECK(RenderTargetBytes(desc) == 4 * 4 * 5 * 4);

    // 함께 쓸 수 없는 조합도 크기는 있다(편집하는 동안의 경고 줄이 읽는다).
    desc = DescOf(TextureDimension::Texture2D, 4, 4);
    desc.format = RenderTargetTextureFormat::RGBA8Srgb;
    desc.supportsStorage = true;
    CHECK(RenderTargetBytes(desc) == 4 * 4 * 4);
    desc.format = RenderTargetTextureFormat::R32Uint;
    desc.autoGenerateMips = true;
    CHECK(RenderTargetBytes(desc) == (16 + 4 + 1) * 4);
    desc.format = static_cast<RenderTargetTextureFormat>(0xff);
    CHECK(RenderTargetBytes(desc) == 0);

    // 32 bit를 넘는 크기와 만들 수 없는 값이다.
    desc = DescOf(TextureDimension::Texture2D, 16384, 16384);
    desc.format = RenderTargetTextureFormat::RGBA32Float;
    CHECK(RenderTargetBytes(desc) == uint64{4} << 30);
    desc.sizeX = 0;
    CHECK(RenderTargetBytes(desc) == 0);
}

TEST(RenderTargetTexture_Normalize) {
    SystemAllocator allocator;
    RenderTargetTexture2D flat(allocator);
    flat.sizeX = 0;
    flat.sizeY = 20000;
    flat.targetFormat = RenderTargetTextureFormat::RGBA8Srgb;
    flat.supportsStorage = true;
    NormalizeRenderTargetSettings(flat, TextureDimension::Texture2D);
    CHECK(flat.sizeX == 1 && flat.sizeY == 16384 && flat.srgb == 1);
    // 함께 쓸 수 없는 조합은 고치지 않는다(쿠킹이 알린다).
    CHECK(flat.supportsStorage && flat.targetFormat == RenderTargetTextureFormat::RGBA8Srgb);
    flat.targetFormat = RenderTargetTextureFormat::RGBA8;
    NormalizeRenderTargetSettings(flat, TextureDimension::Texture2D);
    CHECK(flat.srgb == 0 && flat.sizeX == 1 && flat.sizeY == 16384);

    RenderTargetTexture2DArray array(allocator);
    array.sizeX = 16385;
    array.sizeY = 0;
    array.slices = 5000;
    NormalizeRenderTargetSettings(array, TextureDimension::Texture2DArray);
    CHECK(array.sizeX == 16384 && array.sizeY == 1 && array.slices == 2048);
    array.slices = 0;
    NormalizeRenderTargetSettings(array, TextureDimension::Texture2DArray);
    CHECK(array.slices == 1);

    RenderTargetTextureCube cube(allocator);
    cube.sizeX = 99999;
    NormalizeRenderTargetSettings(cube, TextureDimension::TextureCube);
    CHECK(cube.sizeX == 16384);

    RenderTargetVolumeTexture volume(allocator);
    volume.sizeX = 4096;
    volume.sizeY = 0;
    volume.sizeZ = 2049;
    NormalizeRenderTargetSettings(volume, TextureDimension::Volume);
    CHECK(volume.sizeX == 2048 && volume.sizeY == 1 && volume.sizeZ == 2048);
}

// 설정은 모두 실행 필드다 — 쿠킹 정책(EditorOnly 제외)으로 저장해도 그대로 돌아온다.
// 텍스처 참조 칸(ObjectRef<Texture>)은 render target 넷을 모두 받고, 그래프로 저장하고 읽어도
// 참조와 구체 타입이 남는다.
TEST(RenderTargetTexture_FitsTextureReferences) {
    RenderTargetFixture fixture;
    const TypeId kinds[] = {
        TypeIdOf<RenderTargetTexture2D>(), TypeIdOf<RenderTargetTexture2DArray>(),
        TypeIdOf<RenderTargetTextureCube>(), TypeIdOf<RenderTargetVolumeTexture>()};
    for (const TypeId kind : kinds) {
        ObjectRegistry source(fixture.allocator, fixture.types, {0x5254, 4});
        const ObjectAccessContext access = source.OwnerAccess();
        auto user = source.NewObject<Texture2D>(access, TypeIdOf<Texture2D>());
        REQUIRE(user);
        const ObjectHandle userHandle = user.Value().Handle();
        // 바깥이 user인 자식이라 그래프에 함께 담긴다.
        auto target = source.NewObject<Texture>(access, kind, userHandle, "Target");
        REQUIRE(target);
        const ObjectHandle targetHandle = target.Value().Handle();
        {
            auto borrowed = source.ResolveForWrite<Texture2D>(access, userHandle);
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            REQUIRE(source.SetReference(access, userHandle, value.Value()->compositeTexture,
                                        targetHandle));
            CHECK(value.Value()->compositeTexture.Handle() == targetHandle);
        }

        auto saved = SaveObjectGraph(fixture.allocator, source, access, userHandle, {});
        REQUIRE(saved);
        ObjectRegistry loadedInto(fixture.allocator, fixture.types, {0x5254, 5});
        const ObjectAccessContext reader = loadedInto.OwnerAccess();
        auto loaded = LoadObjectGraph(fixture.allocator, loadedInto, fixture.types, reader,
                                      saved.Value().View());
        REQUIRE(loaded);
        {
            auto borrowed = loadedInto.Resolve<Texture2D>(reader, loaded.Value().Handle());
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            auto type = loadedInto.AcquireType(reader, value.Value()->compositeTexture.Handle());
            REQUIRE(type);
            CHECK(type.Value().Id() == kind);
        }

        loaded.Value().Reset();
        CHECK(loadedInto.Shutdown(reader));
        target.Value().Reset();
        user.Value().Reset();
        CHECK(source.Shutdown(access));
    }
}

TEST(RenderTargetTexture_GraphRoundTrip) {
    RenderTargetFixture fixture;
    ObjectRegistry source(fixture.allocator, fixture.types, {0x5254, 2});
    const ObjectAccessContext access = source.OwnerAccess();
    auto created = source.NewObject<RenderTargetTexture2DArray>(
        access, TypeIdOf<RenderTargetTexture2DArray>());
    REQUIRE(created);
    {
        auto borrowed =
            source.ResolveForWrite<RenderTargetTexture2DArray>(access, created.Value().Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        RenderTargetTexture2DArray& texture = *value.Value();
        texture.targetFormat = RenderTargetTextureFormat::RG16Float;
        texture.clearColor = LinearColor(0.25f, 0.5f, 2.0f, 0.0f);
        texture.supportsStorage = true;
        texture.autoGenerateMips = true;
        texture.mipsFilter = TextureFilter::Nearest;
        texture.sizeX = 128;
        texture.sizeY = 64;
        texture.slices = 3;
        texture.addressX = TextureAddress::Clamp;
        texture.addressY = TextureAddress::Mirror;
    }

    const uint32 policies[] = {0, static_cast<uint32>(FieldFlags::EditorOnly)};
    for (uint32 excluded : policies) {
        ObjectGraphSaveOptions options;
        options.policy.excludedFlags = excluded;
        auto saved =
            SaveObjectGraph(fixture.allocator, source, access, created.Value().Handle(), options);
        REQUIRE(saved);
        ObjectRegistry target(fixture.allocator, fixture.types, {0x5254, 3});
        auto loaded = LoadObjectGraph(fixture.allocator, target, fixture.types,
                                      target.OwnerAccess(), saved.Value().View());
        REQUIRE(loaded);
        {
            auto borrowed = target.Resolve<RenderTargetTexture2DArray>(target.OwnerAccess(),
                                                                       loaded.Value().Handle());
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            const RenderTargetTexture2DArray& texture = *value.Value();
            const RenderTargetTextureDesc desc =
                ReadRenderTargetDesc(texture, TextureDimension::Texture2DArray);
            CHECK(desc.format == RenderTargetTextureFormat::RG16Float);
            CHECK(desc.clearColor == LinearColor(0.25f, 0.5f, 2.0f, 0.0f));
            CHECK(desc.supportsStorage && desc.autoGenerateMips);
            CHECK(desc.mipsFilter == TextureFilter::Nearest);
            CHECK(desc.sizeX == 128 && desc.sizeY == 64 && desc.slices == 3);
            CHECK(texture.addressX == TextureAddress::Clamp &&
                  texture.addressY == TextureAddress::Mirror);
        }

        loaded.Value().Reset();
        CHECK(target.Shutdown(target.OwnerAccess()));
    }

    created.Value().Reset();
    CHECK(source.Shutdown(access));
}

} // namespace render_target_texture_tests_file
