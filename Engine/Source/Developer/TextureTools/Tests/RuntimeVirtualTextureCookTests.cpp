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
#include <RenderData/RenderDataModule.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureTools/RuntimeVirtualTextureCook.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <VirtualTextureTypes/VirtualTextureTypes.h>

// 런타임 가상 텍스처 쿠킹 시험이다(Docs/Design/VirtualTexture 5.1절): 쿠킹한 값이 그대로 읽히는지,
// 만들 수 없는 값의 진단, 처리기 등록.
using namespace rocks;
namespace runtime_virtual_texture_cook_tests_file {

namespace {

// 에디터 패키지 하나와, 쿠킹한 byte를 읽을 Registry다.
struct VirtualTextureCookScene {
    VirtualTextureCookScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator), bulk(allocator),
          profile(allocator), entry(allocator) {
        ready = RegisterTextureTypes(registration).IsOk() &&
                RegisterRenderDataTypes(registration).IsOk() &&
                RegisterVirtualTextureTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto first = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                        ContextId{0x525654ull, 1}, options);
        auto second = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                         ContextId{0x525654ull, 2}, options);
        if (first && second) {
            editor = Move(first.Value());
            cooked = Move(second.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr &&
                static_cast<bool>(profile.id.TryAssign("Windows"));
    }

    ~VirtualTextureCookScene() noexcept {
        loaded.Reset();
        package.Reset();
        editor.Reset();
        cooked.Reset();
        CHECK(registration.Unregister());
    }

    bool Make(TypeId type) noexcept {
        package.Reset();
        entry.id = AssetId{Guid{0x52564552565456ull, 7}};
        auto made = NewPackage(*editor, editor->OwnerAccess(), entry.id, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        auto created = editor->NewObject<Asset>(editor->OwnerAccess(), type, package.Handle(), "");
        if (!created) {
            return false;
        }

        asset = created.Value().Handle();
        return true;
    }

    template <class Fn>
    void Edit(Fn&& fn) noexcept {
        auto borrowed =
            editor->ResolveForWrite<RuntimeVirtualTexture>(editor->OwnerAccess(), asset);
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
    const RuntimeVirtualTexture* Load(Span<const uint8> bytes) noexcept {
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

        auto borrowed =
            cooked->Resolve<RuntimeVirtualTexture>(cooked->OwnerAccess(), child.Value());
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
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> package;
    RootRef<Object> loaded;
    ObjectHandle asset{};
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    AssetDiagnostic failure;
    RuntimeVirtualTextureCookProcessor processor;
    bool ready = false;
};

} // namespace

TEST(RuntimeVirtualTextureCook_KeepsEveryValue) {
    VirtualTextureCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(TypeIdOf<RuntimeVirtualTexture>()));
    // 새 에셋의 값은 값 구조의 기본값과 같다.
    scene.Edit([](RuntimeVirtualTexture& value) noexcept {
        CHECK(value.Values() == RuntimeVirtualTextureValues{});
    });
    RuntimeVirtualTextureValues expected;
    scene.Edit([&expected](RuntimeVirtualTexture& value) noexcept {
        value.tileCountLog2 = 17;
        value.isAdaptive = true;
        value.tileSize = VirtualTextureTileSize::Texels512;
        value.tileBorder = VirtualTextureTileBorder::Texels6;
        value.content = VirtualTextureContent::BaseColorNormalRoughness;
        value.compressTextures = false;
        value.removeLowMips = 3;
        value.clearTextures = false;
        value.continuousUpdate = true;
        value.useLowQualityCompression = true;
        value.useCustomPriority = true;
        value.customPriority = VirtualTexturePriority::Lowest;
        value.customMaterialData = Vec4(1.0f, -2.0f, 0.5f, 4.0f);
        expected = value.Values();
    });
    // 모든 칸이 기본값과 다르다. 값 구조에 칸을 더하고 Values에서 빠뜨리면 여기서 걸린다.
    const RuntimeVirtualTextureValues plain;
    CHECK(expected.tileCountLog2 == 17 && expected.isAdaptive != plain.isAdaptive);
    CHECK(expected.tileSize != plain.tileSize && expected.tileBorder != plain.tileBorder);
    CHECK(expected.content != plain.content);
    CHECK(expected.compressTextures != plain.compressTextures);
    CHECK(expected.removeLowMips != plain.removeLowMips);
    CHECK(expected.clearTextures != plain.clearTextures);
    CHECK(expected.continuousUpdate != plain.continuousUpdate);
    CHECK(expected.useLowQualityCompression != plain.useLowQualityCompression);
    CHECK(expected.useCustomPriority != plain.useCustomPriority);
    CHECK(expected.customPriority != plain.customPriority);
    CHECK(!(expected.customMaterialData == plain.customMaterialData));
    MemoryPackageSink sink(scene.allocator);
    REQUIRE(scene.Cook(sink));
    const RuntimeVirtualTexture* loaded = scene.Load(sink.Bytes());
    REQUIRE(loaded != nullptr);
    CHECK(loaded->Values() == expected);
}

// adaptive를 끄면 저장한 타일 수는 남고 상한까지만 읽는다. 다시 켜면 돌아온다.
TEST(RuntimeVirtualTextureCook_PlainTableLimitsTheTileCount) {
    VirtualTextureCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(TypeIdOf<RuntimeVirtualTexture>()));
    scene.Edit([](RuntimeVirtualTexture& value) noexcept {
        value.tileCountLog2 = 20;
        CHECK(value.Values().tileCountLog2 == 12);
        value.isAdaptive = true;
        CHECK(value.Values().tileCountLog2 == 20);
        value.isAdaptive = false;
        value.tileCountLog2 = 21;
        CHECK(CheckRuntimeVirtualTexture(value.Values()) == RuntimeVirtualTextureIssue::Range);
    });
}

TEST(RuntimeVirtualTextureCook_Failures) {
    VirtualTextureCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(TypeIdOf<RuntimeVirtualTexture>()));
    struct Row {
        void (*edit)(RuntimeVirtualTexture&) noexcept;
        RuntimeVirtualTextureIssue issue;
    };
    const Row rows[] = {
        {[](RuntimeVirtualTexture& value) noexcept { value.tileCountLog2 = 21; },
         RuntimeVirtualTextureIssue::Range},
        {[](RuntimeVirtualTexture& value) noexcept {
             value.tileCountLog2 = 8;
             value.tileSize = static_cast<VirtualTextureTileSize>(100);
         },
         RuntimeVirtualTextureIssue::Value},
    };
    for (const Row& row : rows) {
        scene.Edit(row.edit);
        MemoryPackageSink sink(scene.allocator);
        CHECK(scene.Cook(sink).Error() == ErrorCode::InvalidArgument);
        CHECK(scene.failure.code == AssetDiagnosticCode::InvalidSetting);
        CHECK(scene.failure.asset == scene.entry.id);
        CHECK(scene.failure.detail == static_cast<uint64>(row.issue));
        CHECK(sink.Bytes().IsEmpty());
    }

    // 다른 클래스의 대표 에셋이다.
    REQUIRE(scene.Make(TypeIdOf<Texture2D>()));
    MemoryPackageSink sink(scene.allocator);
    CHECK(scene.Cook(sink).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.failure.code == AssetDiagnosticCode::TypeMismatch);

    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.allocator, scene.types, fallback);
    REQUIRE(RegisterRuntimeVirtualTextureCookProcessor(&scene.processor, table));
    auto found = table.Find(TypeIdOf<RuntimeVirtualTexture>());
    CHECK(found && found.Value() == &scene.processor);
    CHECK(RegisterRuntimeVirtualTextureCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace runtime_virtual_texture_cook_tests_file
