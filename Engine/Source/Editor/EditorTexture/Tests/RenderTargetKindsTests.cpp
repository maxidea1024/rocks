#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/RenderTargetKinds.h"

#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>

// render target 종류 등록 시험이다(Docs/Design/RenderTargetTexture.ko.md 4.3절): 종류 넷이 Texture
// 묶음의 새 에셋 메뉴에 오르고, 넷을 묶는 추상 종류는 만들지 못하며, 새 에셋의 크기는 UE factory
// 기본값이다. 세션 없이 만들면 NotReady고, 이름이 겹치면 올린 것을 모두 되감는다.
namespace render_target_kinds_tests_file {

using namespace rocks;
using editor::AssetKindRegistry;
using editor::RenderTargetKinds;
using editor::ShellExtensions;

TEST(RenderTargetKinds_RegisterAndRollBack) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    AssetKindRegistry kinds(allocator, nullptr);
    RenderTargetKinds registration(allocator);
    const TypeId types[] = {
        ObjectTypeIdOf<RenderTargetTexture2D>(), ObjectTypeIdOf<RenderTargetTexture2DArray>(),
        ObjectTypeIdOf<RenderTargetTextureCube>(), ObjectTypeIdOf<RenderTargetVolumeTexture>()};

    // 마지막 종류가 이미 있으면 앞의 셋도 남지 않는다.
    auto clash = kinds.Register({.type = types[3], .displayName = Text(Invariant("Other"))});
    REQUIRE(clash);
    CHECK(registration.Register(kinds, extensions, nullptr, {}).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(kinds.Count() == 1);
    clash.Value().Reset();

    REQUIRE(registration.Register(kinds, extensions, nullptr, {}));
    CHECK(kinds.Count() == editor::RenderTargetKindCount + 1);
    const TypeId baseType = ObjectTypeIdOf<RenderTargetTexture>();
    REQUIRE(kinds.FindExact(baseType) != nullptr);
    CHECK(kinds.FindExact(baseType)->isAbstract && !kinds.CanCreate(baseType));
    for (TypeId type : types) {
        const editor::AssetKindDesc* kind = kinds.FindExact(type);
        REQUIRE(kind != nullptr);
        CHECK(kind->categories == editor::AssetCategoryBit(editor::AssetCategory::Texture));
        CHECK(kinds.CanCreate(type) && !kind->isAbstract);
        // 에셋 세션이 붙지 않았다.
        CHECK(kinds.Create({.path = "/Game/NewRenderTarget", .type = type}).Error() ==
              ErrorCode::NotReady);
    }

    CHECK(kinds.FindExact(types[0])->displayName.SourcePattern() == "Render Target");
    CHECK(kinds.FindExact(types[0])->createSection.IsEmpty());
    for (usize index = 1; index < 4; ++index) {
        CHECK(kinds.FindExact(types[index])->createSection.SourcePattern() == "Render Target");
    }

    CHECK(registration.Register(kinds, extensions, nullptr, {}).Error() ==
          ErrorCode::AlreadyExists);
    registration.Release();
    CHECK(kinds.Count() == 0);
}

TEST(RenderTargetKinds_NewAssetSizes) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration module(types, allocator);
    REQUIRE(RegisterTextureTypes(module));
    {
        ObjectRegistry objects(allocator, types, {0x5254, 1});
        const ObjectAccessContext access = objects.OwnerAccess();
        const auto fill = [&](TypeId type, TextureDimension dimension,
                              RenderTargetTextureDesc& out) noexcept {
            auto made = objects.NewObject<RenderTargetTexture>(access, type);
            REQUIRE(made);
            REQUIRE(editor::FillNewRenderTarget(objects, access, made.Value().Handle()));
            auto borrowed = objects.Resolve<RenderTargetTexture>(access, made.Value().Handle());
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            out = ReadRenderTargetDesc(*value.Value(), dimension);
        };
        RenderTargetTextureDesc flat;
        fill(TypeIdOf<RenderTargetTexture2D>(), TextureDimension::Texture2D, flat);
        CHECK(flat.sizeX == 256 && flat.sizeY == 256);
        RenderTargetTextureDesc array;
        fill(TypeIdOf<RenderTargetTexture2DArray>(), TextureDimension::Texture2DArray, array);
        CHECK(array.sizeX == 256 && array.sizeY == 256 && array.slices == 1);
        RenderTargetTextureDesc cube;
        fill(TypeIdOf<RenderTargetTextureCube>(), TextureDimension::TextureCube, cube);
        CHECK(cube.sizeX == 256 && cube.sizeY == 256);
        RenderTargetTextureDesc volume;
        fill(TypeIdOf<RenderTargetVolumeTexture>(), TextureDimension::Volume, volume);
        CHECK(volume.sizeX == 64 && volume.sizeY == 64 && volume.sizeZ == 64);

        auto plain = objects.NewObject<Texture2D>(access, TypeIdOf<Texture2D>());
        REQUIRE(plain);
        CHECK(editor::FillNewRenderTarget(objects, access, plain.Value().Handle()).Error() ==
              ErrorCode::TypeMismatch);
        plain.Value().Reset();
        CHECK(objects.Shutdown(access));
    }

    CHECK(module.Unregister());
    CHECK(types.Shutdown());
}

} // namespace render_target_kinds_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
