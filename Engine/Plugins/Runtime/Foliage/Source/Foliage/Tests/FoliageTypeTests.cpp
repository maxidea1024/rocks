// 식생 타입 에셋의 시험(Docs/Design/Foliage 8.3절): UE와 같은 기본값, 값 검사의 경계, 패키지
// 왕복(에디터·쿠킹)과 다시 저장한 byte, 메시가 hard 의존으로 적히는지.
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Material/MaterialModule.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <TestSupport/Test.h>

namespace rocks::test::foliage_type_tests_file {

namespace {

constexpr uint64 FoliageTypeId = 0x7f10;
constexpr uint64 FoliageMeshId = 0x7f11;
constexpr uint64 FoliageVirtualTextureId = 0x7f12;
constexpr uint64 FoliagePhysicalMaterialId = 0x7f13;

// 식생 타입 하나가 든 패키지다.
struct FoliageTypeRig {
    explicit FoliageTypeRig(PackageKind kind = PackageKind::Editor) noexcept {
        if (!env.Ready() || !RegisterMeshTypes(env.modules) ||
            !RegisterMaterialTypes(env.modules) || !RegisterFoliageTypes(env.modules)) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made =
            NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(FoliageTypeId), kind);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        handle = asset_test::Make<FoliageTypeStaticMesh>(
            registry, GeneratedType<FoliageTypeStaticMesh>::Id(), package.Handle(), "");
        type = asset_test::Pointer<FoliageTypeStaticMesh>(registry, handle);
    }

    asset_test::AssetEnv env;
    RootRef<Package> package;
    ObjectHandle handle;
    FoliageTypeStaticMesh* type = nullptr;
};

bool Rejected(const FoliageType& type) noexcept {
    auto valid = type.ValidateValues();
    return !valid && valid.Error() == ErrorCode::InvalidArgument;
}

// 기본이 아닌 값을 넣는다. 참조는 soft 둘뿐이라 대상 패키지가 없어도 된다.
bool FillValues(Allocator& allocator, FoliageTypeStaticMesh& type) noexcept {
    type.mobility = ComponentMobility::Movable;
    type.startCullDistance = 5000;
    type.endCullDistance = 9000;
    type.castShadow = false;
    type.castShadowAsTwoSided = true;
    type.receivesDecals = true;
    type.evaluateWorldPositionOffset = false;
    type.worldPositionOffsetDisableDistance = 300;
    type.lightingChannels.channel2 = true;
    type.renderCustomDepth = true;
    type.customDepthStencilWriteMask = RendererStencilMask::Mask4;
    type.customDepthStencilValue = 17;
    type.translucencySortPriority = -3;
    type.virtualTextureCullMips = 2;
    type.virtualTextureMainPass = VirtualTextureMainPass::Always;
    type.bodySettings.notifyRigidBodyCollision = true;
    type.enableDensityScaling = true;
    type.enableCullDistanceScaling = true;
    type.enableDiscardOnLoad = true;
    return type.collisionProfileName.TryAssign("BlockAll") &&
           type.virtualTextures.TryEmplaceBack(allocator) &&
           type.virtualTextures[0].TryAssign(asset_test::FixedId(FoliageVirtualTextureId),
                                             StringView()) &&
           type.bodySettings.physMaterialOverride.TryAssign(
               asset_test::FixedId(FoliagePhysicalMaterialId), StringView());
}

void CheckRoundTrip(PackageKind kind) noexcept {
    FoliageTypeRig rig(kind);
    REQUIRE(rig.type != nullptr && FillValues(rig.env.allocator, *rig.type));
    const PackageWriteOptions options =
        kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
    const Array<uint8> bytes =
        asset_test::Write(rig.env.allocator, *rig.env.source, rig.package.Handle(), options);
    REQUIRE(!bytes.IsEmpty());

    Array<uint8> files[1] = {asset_test::Copy(rig.env.allocator, bytes.View())};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    ObjectRegistry& target = *rig.env.target;
    REQUIRE(asset_test::LoadAll(rig.env, target, files, kind, nullptr, roots, handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const auto* loaded = asset_test::Pointer<FoliageTypeStaticMesh>(target, found.Value());
    REQUIRE(loaded != nullptr);
    CHECK(loaded->mobility == ComponentMobility::Movable);
    CHECK(loaded->startCullDistance == 5000 && loaded->endCullDistance == 9000);
    CHECK(!loaded->castShadow && loaded->castShadowAsTwoSided && loaded->receivesDecals);
    CHECK(!loaded->evaluateWorldPositionOffset);
    CHECK(loaded->worldPositionOffsetDisableDistance == 300);
    CHECK(loaded->lightingChannels == rig.type->lightingChannels);
    CHECK(loaded->customDepthStencilWriteMask == RendererStencilMask::Mask4);
    CHECK(loaded->customDepthStencilValue == 17 && loaded->translucencySortPriority == -3);
    CHECK(loaded->virtualTextureCullMips == 2);
    CHECK(loaded->virtualTextureMainPass == VirtualTextureMainPass::Always);
    REQUIRE(loaded->virtualTextures.Size() == 1);
    CHECK(loaded->virtualTextures[0].asset == asset_test::FixedId(FoliageVirtualTextureId));
    CHECK(loaded->collisionProfileName.View() == "BlockAll");
    CHECK(loaded->bodySettings.notifyRigidBodyCollision);
    CHECK(loaded->bodySettings.physMaterialOverride.asset ==
          asset_test::FixedId(FoliagePhysicalMaterialId));
    CHECK(loaded->enableDensityScaling && loaded->enableCullDistanceScaling);
    CHECK(loaded->enableDiscardOnLoad);
    CHECK(loaded->ValidateValues());

    auto contents =
        ReadPackage(rig.env.allocator, bytes.View(), asset_test::LoadOptions(kind).read);
    REQUIRE(contents);
    const Array<uint8> resaved =
        asset_test::ResaveAsRead(rig.env.allocator, target, handles[0], contents.Value());
    CHECK(asset_test::SameBytes(bytes.View(), resaved.View()));
}

} // namespace

// UE UFoliageType 생성자의 값이다(InstancedFoliage.cpp).
TEST(Foliage_TypeDefaultsMatchUe) {
    FoliageTypeRig rig;
    REQUIRE(rig.type != nullptr);
    const FoliageTypeStaticMesh& type = *rig.type;
    CHECK(type.mobility == ComponentMobility::Static);
    CHECK(type.startCullDistance == 0 && type.endCullDistance == 0);
    CHECK(type.castShadow && type.castDynamicShadow && type.castContactShadow);
    CHECK(!type.castShadowAsTwoSided && !type.receivesDecals && !type.affectDistanceFieldLighting);
    CHECK(type.affectDynamicIndirectLighting && type.visibleInRayTracing);
    CHECK(type.visibleInReflectionCaptures && type.evaluateWorldPositionOffset);
    CHECK(type.worldPositionOffsetDisableDistance == 0);
    CHECK(type.lightingChannels == LightingChannels{});
    CHECK(!type.renderCustomDepth && type.customDepthStencilValue == 0);
    CHECK(type.customDepthStencilWriteMask == RendererStencilMask::Default);
    CHECK(type.translucencySortPriority == 0);
    CHECK(type.virtualTextures.IsEmpty() && type.virtualTextureCullMips == 0);
    CHECK(type.virtualTextureMainPass == VirtualTextureMainPass::FromVirtualTexture);
    CHECK(type.collisionProfileName.View() == "NoCollision");
    CHECK(!type.enableDensityScaling && !type.enableCullDistanceScaling);
    CHECK(!type.enableDiscardOnLoad);
    CHECK(type.mesh.Handle().IsNull() && type.overrideMaterials.IsEmpty());
    CHECK(type.ValidateValues());
}

// 경계 값은 받고 경계 밖은 거부한다.
TEST(Foliage_TypeValidateBounds) {
    FoliageTypeRig rig;
    REQUIRE(rig.type != nullptr);
    FoliageTypeStaticMesh& type = *rig.type;
    const auto checkInt = [&](int32& field, int32 inside, int32 outside) noexcept {
        const int32 before = field;
        field = inside;
        CHECK(type.ValidateValues());
        field = outside;
        CHECK(Rejected(type));
        field = -1;
        CHECK(Rejected(type));
        field = before;
    };
    checkInt(type.virtualTextureCullMips, 7, 8);
    checkInt(type.customDepthStencilValue, 255, 256);

    type.worldPositionOffsetDisableDistance = -1;
    CHECK(Rejected(type));
    type.worldPositionOffsetDisableDistance = 0;

    // 끝 거리가 0이면 자르지 않으므로 시작 거리와 견주지 않는다.
    type.startCullDistance = 100;
    CHECK(type.ValidateValues());
    type.endCullDistance = 100;
    CHECK(type.ValidateValues());
    type.endCullDistance = 99;
    CHECK(Rejected(type));
    type.endCullDistance = -1;
    CHECK(Rejected(type));
    type.endCullDistance = 0;
    type.startCullDistance = -1;
    CHECK(Rejected(type));
    type.startCullDistance = 0;

    type.mobility = static_cast<ComponentMobility>(3);
    CHECK(Rejected(type));
    type.mobility = ComponentMobility::Static;
    type.customDepthStencilWriteMask = static_cast<RendererStencilMask>(10);
    CHECK(Rejected(type));
    type.customDepthStencilWriteMask = RendererStencilMask::Mask128;
    type.virtualTextureMainPass = static_cast<VirtualTextureMainPass>(3);
    CHECK(Rejected(type));
    type.virtualTextureMainPass = VirtualTextureMainPass::Never;
    CHECK(type.ValidateValues());

    type.collisionProfileName.Clear();
    CHECK(Rejected(type));
    REQUIRE(type.collisionProfileName.TryAssign("NoCollision"));
    for (usize index = 0; index < FoliageType::MaxVirtualTextures; ++index) {
        REQUIRE(type.virtualTextures.TryEmplaceBack(rig.env.allocator));
    }

    CHECK(type.ValidateValues());
    REQUIRE(type.virtualTextures.TryEmplaceBack(rig.env.allocator));
    CHECK(Rejected(type));
}

TEST(Foliage_TypeRoundTripEditor) {
    CheckRoundTrip(PackageKind::Editor);
}

TEST(Foliage_TypeRoundTripCooked) {
    CheckRoundTrip(PackageKind::Cooked);
}

// 메시가 hard 의존이라야 레벨을 쿠킹할 때 메시까지 간다(8.3절). 가상 텍스처와 물리 재질은 soft이고
// 쿠킹 처리기가 따라간다.
TEST(Foliage_TypeKeepsMeshAsHardDependency) {
    FoliageTypeRig rig;
    REQUIRE(rig.type != nullptr && FillValues(rig.env.allocator, *rig.type));
    ObjectRegistry& registry = *rig.env.source;
    auto meshPackage = NewPackage(registry, registry.OwnerAccess(),
                                  asset_test::FixedId(FoliageMeshId), PackageKind::Editor);
    REQUIRE(meshPackage);
    const ObjectHandle mesh = asset_test::Make<StaticMesh>(
        registry, GeneratedType<StaticMesh>::Id(), meshPackage.Value().Handle(), "");
    REQUIRE(!mesh.IsNull());
    REQUIRE(asset_test::WithBorrow<FoliageTypeStaticMesh>(
        registry, rig.handle, [&](FoliageTypeStaticMesh& type) noexcept {
            return registry.SetReference(registry.OwnerAccess(), rig.handle, type.mesh, mesh)
                .IsOk();
        }));

    const Array<uint8> bytes = asset_test::Write(rig.env.allocator, registry, rig.package.Handle(),
                                                 asset_test::EditorOptions());
    REQUIRE(!bytes.IsEmpty());
    auto contents = ReadPackage(rig.env.allocator, bytes.View(),
                                asset_test::LoadOptions(PackageKind::Editor).read);
    REQUIRE(contents);
    const auto kindOf = [&](uint64 id, PackageDependencyKind kind) noexcept {
        for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
            if (entry.asset == asset_test::FixedId(id)) {
                return entry.kind == kind;
            }
        }

        return false;
    };
    CHECK(kindOf(FoliageMeshId, PackageDependencyKind::Hard));
    CHECK(kindOf(FoliageVirtualTextureId, PackageDependencyKind::Soft));
    CHECK(kindOf(FoliagePhysicalMaterialId, PackageDependencyKind::Soft));
}

} // namespace rocks::test::foliage_type_tests_file
