#include "TextureImportTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/RenderTargetTextureCook.h>
#include <TextureTools/TextureCook.h>

// render target 쿠킹 시험이다(Docs/Design/RenderTargetTexture 4.3절): 클래스 넷의 쿠킹
// 패키지(샘플러·srgb·설정, bulk 없음), 만들 수 없는 값의 진단, 쓰기 실패 뒤의 에디터 객체, 처리기와
// 정리 hook이 텍스처의 것보다 가까운 타입으로 골라지는지.
using namespace rocks;
namespace render_target_texture_cook_tests_file {

namespace {

class RefusingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }
};

// 에디터 패키지 하나와, 쿠킹한 byte를 읽을 Registry다.
struct RenderTargetCookScene {
    RenderTargetCookScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator), bulk(allocator),
          profile(allocator), entry(allocator) {
        ready = RegisterTextureTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto first = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x52544bull, 1}, options);
        auto second = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                         ContextId{0x52544bull, 2}, options);
        if (first && second) {
            editor = Move(first.Value());
            cooked = Move(second.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr &&
                static_cast<bool>(profile.id.TryAssign("Windows"));
    }

    ~RenderTargetCookScene() noexcept {
        loaded.Reset();
        package.Reset();
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    bool Make(uint64 id, TypeId type) noexcept {
        package.Reset();
        entry.id = AssetId{Guid{0x52454e4445525447ull, id}};
        auto made = NewPackage(*editor, editor->OwnerAccess(), entry.id, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created =
            editor->NewObject<Texture>(editor->OwnerAccess(), type, package.Handle(), "");
        if (!created) {
            return false;
        }

        texture = created.Value().Handle();
        return true;
    }

    template <class T, class Fn>
    void Edit(Fn&& fn) noexcept {
        auto borrowed = editor->ResolveForWrite<T>(editor->OwnerAccess(), texture);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        fn(*value.Value());
    }

    Result<void> Cook(PackageSink& sink) noexcept {
        failure = AssetDiagnostic{};
        Array<CookDiagnostic> warnings(allocator);
        CookContext context;
        context.allocator = &allocator;
        context.registry = editor.Get();
        context.access = editor->OwnerAccess();
        context.package = package.Handle();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &sink;
        context.failure = &failure;
        context.warnings = &warnings;
        return processor.Cook(context);
    }

    // 쿠킹한 byte를 읽고 대표 에셋을 준다(실패하면 null). 다음 호출까지 산다.
    const Texture* Load(Span<const uint8> bytes) noexcept {
        loaded.Reset();
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes)) {
            return nullptr;
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto state = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *cooked, types,
                                                          cooked->OwnerAccess(), options);
        if (!state || !state.Value()->Prepare(Move(copy), nullptr)) {
            return nullptr;
        }

        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {state.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return nullptr;
        }

        loaded = Move(roots[0]);
        auto child = cooked->FindChild(cooked->OwnerAccess(), handles[0], "");
        if (!child) {
            return nullptr;
        }

        auto borrowed = cooked->Resolve<Texture>(cooked->OwnerAccess(), child.Value());
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 쿠킹이 잠시 바꾼 칸이 처음 값인지다.
    bool EditorUntouched(uint8 srgb) noexcept {
        bool same = false;
        Edit<Texture>([&](Texture& value) noexcept {
            const TextureSamplerSettings& sampler = value.platformData.sampler;
            const TextureSamplerSettings plain;
            same = value.srgb == srgb && sampler.filter == plain.filter &&
                   sampler.addressU == plain.addressU && sampler.addressV == plain.addressV &&
                   sampler.addressW == plain.addressW && sampler.maxAniso == plain.maxAniso;
        });
        return same;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> package;
    RootRef<Object> loaded;
    ObjectHandle texture{};
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    AssetDiagnostic failure;
    RenderTargetTextureCookProcessor processor;
    bool ready = false;
};

} // namespace

TEST(RenderTargetTextureCook_FourClasses) {
    RenderTargetCookScene scene;
    REQUIRE(scene.ready);
    TextureLodGroup group;
    group.minMagFilter = TextureLodMinMagFilter::Aniso;
    group.mipFilter = TextureLodMipFilter::Linear;
    group.maxAniso = 4;
    REQUIRE(scene.profile.textureLodGroups.InsertOrAssign(TextureGroup::RenderTarget, group));

    REQUIRE(scene.Make(1, TypeIdOf<RenderTargetTexture2D>()));
    scene.Edit<RenderTargetTexture2D>([](RenderTargetTexture2D& value) noexcept {
        value.sizeX = 32;
        value.sizeY = 16;
        value.targetFormat = RenderTargetTextureFormat::RGBA8Srgb;
        value.addressX = TextureAddress::Mirror;
        value.addressY = TextureAddress::Wrap;
        // hook을 거치지 않은 값이다 — 쿠킹이 형식에 맞춘다.
        value.srgb = 0;
    });
    {
        MemoryPackageSink sink(scene.allocator);
        REQUIRE(scene.Cook(sink));
        CHECK(scene.EditorUntouched(0));
        const Texture* texture = scene.Load(sink.Bytes());
        REQUIRE(texture != nullptr);
        const RenderTargetTextureDesc desc = ReadRenderTargetDesc(
            static_cast<const RenderTargetTexture&>(*texture), TextureDimension::Texture2D);
        CHECK(texture->srgb == 1);
        CHECK(desc.sizeX == 32 && desc.sizeY == 16);
        CHECK(desc.format == RenderTargetTextureFormat::RGBA8Srgb);
        CHECK(desc.sampler.filter == TextureSamplerFilter::AnisotropicLinear);
        CHECK(desc.sampler.maxAniso == 4);
        CHECK(desc.sampler.addressU == TextureAddress::Mirror);
        CHECK(desc.sampler.addressV == TextureAddress::Wrap);
        CHECK(desc.sampler.addressW == TextureAddress::Clamp);
        // 픽셀은 없다.
        CHECK(texture->platformData.numMips == 0 && texture->platformData.mips.IsEmpty());
        CHECK(texture->platformData.tailBulk.IsEmpty());
    }

    REQUIRE(scene.Make(2, TypeIdOf<RenderTargetTexture2DArray>()));
    scene.Edit<RenderTargetTexture2DArray>([](RenderTargetTexture2DArray& value) noexcept {
        value.slices = 5;
        value.filter = TextureFilter::Nearest;
        value.addressX = TextureAddress::Clamp;
        value.addressY = TextureAddress::Mirror;
        value.srgb = 1;
    });
    {
        MemoryPackageSink sink(scene.allocator);
        REQUIRE(scene.Cook(sink));
        CHECK(scene.EditorUntouched(1));
        const Texture* texture = scene.Load(sink.Bytes());
        REQUIRE(texture != nullptr);
        const RenderTargetTextureDesc desc = ReadRenderTargetDesc(
            static_cast<const RenderTargetTexture&>(*texture), TextureDimension::Texture2DArray);
        CHECK(texture->srgb == 0 && desc.slices == 5);
        CHECK(desc.sampler.filter == TextureSamplerFilter::Point);
        CHECK(desc.sampler.addressU == TextureAddress::Clamp);
        CHECK(desc.sampler.addressV == TextureAddress::Mirror);
    }

    struct Row {
        TypeId type;
        TextureDimension dimension;
    };
    const Row rows[] = {{TypeIdOf<RenderTargetTextureCube>(), TextureDimension::TextureCube},
                        {TypeIdOf<RenderTargetVolumeTexture>(), TextureDimension::Volume}};
    uint64 id = 3;
    for (const Row& row : rows) {
        REQUIRE(scene.Make(id++, row.type));
        MemoryPackageSink sink(scene.allocator);
        REQUIRE(scene.Cook(sink));
        const Texture* texture = scene.Load(sink.Bytes());
        REQUIRE(texture != nullptr);
        const RenderTargetTextureDesc desc =
            ReadRenderTargetDesc(static_cast<const RenderTargetTexture&>(*texture), row.dimension);
        CHECK(desc.sampler.addressU == TextureAddress::Clamp);
        CHECK(desc.sampler.addressV == TextureAddress::Clamp);
        CHECK(desc.sampler.addressW == TextureAddress::Clamp);
    }
}

TEST(RenderTargetTextureCook_Failures) {
    RenderTargetCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(1, TypeIdOf<RenderTargetTexture2D>()));
    struct Row {
        void (*edit)(RenderTargetTexture2D&) noexcept;
        RenderTargetTextureIssue issue;
    };
    const Row rows[] = {
        {[](RenderTargetTexture2D& value) noexcept { value.sizeX = 0; },
         RenderTargetTextureIssue::Size},
        {[](RenderTargetTexture2D& value) noexcept {
             value.sizeX = 1;
             value.mipsFilter = static_cast<TextureFilter>(200);
         },
         RenderTargetTextureIssue::Value},
        {[](RenderTargetTexture2D& value) noexcept {
             value.mipsFilter = TextureFilter::Default;
             value.targetFormat = RenderTargetTextureFormat::RGBA8Srgb;
             value.supportsStorage = true;
         },
         RenderTargetTextureIssue::SrgbStorage},
        {[](RenderTargetTexture2D& value) noexcept {
             value.targetFormat = RenderTargetTextureFormat::R32Uint;
             value.autoGenerateMips = true;
         },
         RenderTargetTextureIssue::IntegerMips},
    };
    for (const Row& row : rows) {
        scene.Edit<RenderTargetTexture2D>(row.edit);
        MemoryPackageSink sink(scene.allocator);
        CHECK(scene.Cook(sink).Error() == ErrorCode::InvalidArgument);
        CHECK(scene.failure.code == AssetDiagnosticCode::InvalidSetting);
        CHECK(scene.failure.asset == scene.entry.id);
        CHECK(scene.failure.detail == static_cast<uint64>(row.issue));
        CHECK(sink.Bytes().IsEmpty() && scene.EditorUntouched(0));
    }

    // 쓰기가 실패해도 잠시 바꾼 칸을 되돌린다.
    REQUIRE(scene.Make(2, TypeIdOf<RenderTargetTexture2D>()));
    scene.Edit<RenderTargetTexture2D>([](RenderTargetTexture2D& value) noexcept {
        value.targetFormat = RenderTargetTextureFormat::RGBA8Srgb;
        value.filter = TextureFilter::Nearest;
    });
    RefusingSink refusing;
    CHECK(scene.Cook(refusing).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.EditorUntouched(0));

    // render target이 아닌 대표 에셋이다.
    REQUIRE(scene.Make(3, TypeIdOf<Texture2D>()));
    MemoryPackageSink sink(scene.allocator);
    CHECK(scene.Cook(sink).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.failure.code == AssetDiagnosticCode::TypeMismatch);
}

// 텍스처 처리기와 render target 처리기는 어느 쪽을 먼저 올려도 가까운 타입이 이긴다.
TEST(RenderTargetTextureCook_Registration) {
    RenderTargetCookScene scene;
    REQUIRE(scene.ready);
    const TypeId targets[] = {
        TypeIdOf<RenderTargetTexture2D>(), TypeIdOf<RenderTargetTexture2DArray>(),
        TypeIdOf<RenderTargetTextureCube>(), TypeIdOf<RenderTargetVolumeTexture>()};
    const bool orders[] = {true, false};
    for (const bool textureFirst : orders) {
        TextureCookProcessor texture;
        DefaultCookProcessor fallback;
        CookProcessorTable table(scene.allocator, scene.types, fallback);
        if (textureFirst) {
            REQUIRE(RegisterTextureCookProcessors(&texture, table));
        }

        REQUIRE(RegisterRenderTargetTextureCookProcessor(&scene.processor, table));
        if (!textureFirst) {
            REQUIRE(RegisterTextureCookProcessors(&texture, table));
        }

        for (TypeId type : targets) {
            auto found = table.Find(type);
            CHECK(found && found.Value() == &scene.processor);
        }

        auto plain = table.Find(TypeIdOf<Texture2D>());
        CHECK(plain && plain.Value() == &texture);
        CHECK(RegisterRenderTargetTextureCookProcessor(&scene.processor, table).Error() ==
              ErrorCode::AlreadyExists);
        CHECK(RegisterRenderTargetTextureCookProcessor(nullptr, table).Error() ==
              ErrorCode::InvalidArgument);
    }
}

// 정리 hook은 텍스처의 규칙 대신 render target의 규칙만 부른다.
TEST(RenderTargetTextureCook_NormalizeHook) {
    texture_import_test::TextureEnv env;
    REQUIRE(env.ready);
    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(RegisterTextureTypeHooks(nullptr, table, tokens));
    const ObjectAccessContext access = env.objects.OwnerAccess();
    auto created = env.objects.NewObject<RenderTargetVolumeTexture>(
        access, TypeIdOf<RenderTargetVolumeTexture>());
    REQUIRE(created);
    const ObjectHandle handle = created.Value().Handle();
    {
        auto borrowed = env.objects.ResolveForWrite<RenderTargetVolumeTexture>(access, handle);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        value.Value()->sizeX = 0;
        value.Value()->sizeZ = 4000;
        // 텍스처 규칙이 돌면 4로 올라간다.
        value.Value()->maxTextureSize = 3;
        value.Value()->targetFormat = RenderTargetTextureFormat::RGBA8Srgb;
    }

    REQUIRE(table.NormalizeSettings(env.objects, access, handle,
                                    TypeIdOf<RenderTargetVolumeTexture>(), AssetId{}, {}));
    {
        auto borrowed = env.objects.Resolve<RenderTargetVolumeTexture>(access, handle);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        CHECK(value.Value()->sizeX == 1 && value.Value()->sizeY == 1);
        CHECK(value.Value()->sizeZ == 2048 && value.Value()->srgb == 1);
        CHECK(value.Value()->maxTextureSize == 3);
    }

    created.Value().Reset();
    tokens.Clear();
}

} // namespace render_target_texture_cook_tests_file
