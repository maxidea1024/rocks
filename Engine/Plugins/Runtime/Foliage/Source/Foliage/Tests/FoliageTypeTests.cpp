// 식생 타입 에셋의 시험(Docs/Design/Foliage 8.3절): UE와 같은 기본값, 값 검사의 경계, 패키지
// 왕복(에디터·쿠킹)과 다시 저장한 byte, 메시가 hard 의존으로 적히는지.
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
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
#if ROCKS_WITH_EDITOR_DATA
constexpr uint64 FoliageTerrainLayerId = 0x7f14;
#endif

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

#if ROCKS_WITH_EDITOR_DATA
bool PlacementRejected(const FoliageType& type) noexcept {
    auto valid = type.ValidatePlacement();
    return !valid && valid.Error() == ErrorCode::InvalidArgument;
}

// 놓을 때 쓰는 값이 기본값과 다른 종류다.
bool FillPlacement(Allocator& allocator, FoliageType& type) noexcept {
    type.density = 40.0f;
    type.scaling = FoliageScaling::LockXY;
    type.scaleX = Interval<float>(0.5f, 1.5f);
    type.vertexColorMasks.blue.enabled = true;
    type.vertexColorMasks.blue.threshold = 0.25f;
    type.zOffset = Interval<float>(-3.0f, 2.0f);
    type.alignToNormal = false;
    type.collisionScale = Vec3d(0.5, 0.6, 0.7);
    type.reapplyScaleZ = true;
    return type.terrainLayers.TryEmplaceBack(allocator) &&
           type.terrainLayers[0].TryAssign(asset_test::FixedId(FoliageTerrainLayerId),
                                           StringView());
}

bool HasFilledPlacement(const FoliageType& type) noexcept {
    return type.density == 40.0f && type.scaling == FoliageScaling::LockXY &&
           type.scaleX == Interval<float>(0.5f, 1.5f) && type.vertexColorMasks.blue.enabled &&
           type.vertexColorMasks.blue.threshold == 0.25f && !type.vertexColorMasks.red.enabled &&
           type.zOffset == Interval<float>(-3.0f, 2.0f) && !type.alignToNormal &&
           type.collisionScale == Vec3d(0.5, 0.6, 0.7) && type.reapplyScaleZ &&
           type.terrainLayers.Size() == 1 &&
           type.terrainLayers[0].asset == asset_test::FixedId(FoliageTerrainLayerId);
}
#endif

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
    type.castStaticShadow = false;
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
    type.navigationGeometryExport = NavigationGeometryExport::Always;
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
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(FillPlacement(rig.env.allocator, *rig.type));
#endif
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
    CHECK(!loaded->castStaticShadow);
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
    CHECK(loaded->navigationGeometryExport == NavigationGeometryExport::Always);
    CHECK(loaded->bodySettings.physMaterialOverride.asset ==
          asset_test::FixedId(FoliagePhysicalMaterialId));
    CHECK(loaded->enableDensityScaling && loaded->enableCullDistanceScaling);
    CHECK(loaded->enableDiscardOnLoad);
    CHECK(loaded->ValidateValues());
#if ROCKS_WITH_EDITOR_DATA
    // 쿠킹한 에셋에는 놓을 때 쓰는 값이 없다.
    CHECK(HasFilledPlacement(*loaded) == (kind == PackageKind::Editor));
    CHECK(loaded->terrainLayers.IsEmpty() == (kind == PackageKind::Cooked));
#endif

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
    CHECK(type.castStaticShadow);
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
    CHECK(type.navigationGeometryExport == NavigationGeometryExport::WhenCollidable);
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
    type.navigationGeometryExport = static_cast<NavigationGeometryExport>(3);
    CHECK(Rejected(type));
    type.navigationGeometryExport = NavigationGeometryExport::Never;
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

#if ROCKS_WITH_EDITOR_DATA
TEST(Foliage_TypePlacementDefaultsMatchUe) {
    FoliageTypeRig rig;
    REQUIRE(rig.type != nullptr);
    const FoliageTypeStaticMesh& type = *rig.type;
    CHECK(type.density == 100.0f && type.densityAdjustmentFactor == 1.0f);
    CHECK(type.radius == 0.0f && type.singleInstanceRadius == 0.0f);
    CHECK(!type.overrideSingleInstanceRadius && type.scaling == FoliageScaling::Uniform);
    const Interval<float> one(1.0f, 1.0f);
    CHECK(type.scaleX == one && type.scaleY == one && type.scaleZ == one);
    CHECK(!type.vertexColorMasks.red.enabled && !type.vertexColorMasks.green.enabled);
    CHECK(!type.vertexColorMasks.blue.enabled && !type.vertexColorMasks.alpha.enabled);
    CHECK(type.vertexColorMasks.alpha.threshold == 0.5f && !type.vertexColorMasks.alpha.invert);
    CHECK(type.zOffset == Interval<float>(0.0f, 0.0f));
    CHECK(type.alignToNormal && type.randomYaw && !type.averageNormal);
    CHECK(type.averageNormalSingleComponent && type.averageNormalSampleCount == 10);
    CHECK(type.alignMaxAngle == 0.0f && type.randomPitchAngle == 0.0f);
    CHECK(type.groundSlopeAngle == Interval<float>(0.0f, 45.0f));
    CHECK(type.height == Interval<float>(-262144.0f, 262144.0f));
    CHECK(type.terrainLayers.IsEmpty() && type.exclusionTerrainLayers.IsEmpty());
    CHECK(type.minimumLayerWeight == 0.5f && type.minimumExclusionLayerWeight == 0.0f);
    CHECK(!type.collisionWithWorld && type.collisionScale == Vec3d(0.9, 0.9, 0.9));
    CHECK(!type.reapplyDensity && !type.reapplyRadius && !type.reapplyAlignToNormal);
    CHECK(!type.reapplyRandomYaw && !type.reapplyScaling && !type.reapplyScaleX);
    CHECK(!type.reapplyScaleY && !type.reapplyScaleZ && !type.reapplyRandomPitchAngle);
    CHECK(!type.reapplyGroundSlope && !type.reapplyHeight && !type.reapplyTerrainLayers);
    CHECK(!type.reapplyZOffset && !type.reapplyCollisionWithWorld);
    CHECK(!type.reapplyVertexColorMask);
    CHECK(type.ValidatePlacement());
}

// 놓을 때 쓰는 값이 틀려도 이미 놓은 것은 보여야 하므로 ValidateValues는 지나간다.
TEST(Foliage_TypeValidatePlacementBounds) {
    FoliageTypeRig rig;
    REQUIRE(rig.type != nullptr);
    FoliageTypeStaticMesh& type = *rig.type;
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const auto checkFloat = [&](float& field, float inside, float outside) noexcept {
        const float before = field;
        field = inside;
        CHECK(type.ValidatePlacement());
        for (const float wrong : {outside, -0.5f, nan}) {
            field = wrong;
            CHECK(PlacementRejected(type) && type.ValidateValues());
        }

        field = before;
    };
    checkFloat(type.density, FoliageType::MaxDensity, 10001.0f);
    checkFloat(type.densityAdjustmentFactor, FoliageType::MaxDensityAdjustmentFactor, 1001.0f);
    checkFloat(type.radius, FoliageType::MaxPlacementRadius, 100001.0f);
    checkFloat(type.singleInstanceRadius, FoliageType::MaxPlacementRadius, 100001.0f);
    checkFloat(type.alignMaxAngle, FoliageType::MaxPlacementAngle, 360.0f);
    checkFloat(type.randomPitchAngle, FoliageType::MaxPlacementAngle, 360.0f);
    checkFloat(type.minimumLayerWeight, 1.0f, 1.1f);
    checkFloat(type.minimumExclusionLayerWeight, 1.0f, 1.1f);
    checkFloat(type.vertexColorMasks.red.threshold, 1.0f, 1.1f);
    checkFloat(type.vertexColorMasks.alpha.threshold, 0.0f, 1.1f);

    const auto checkRange = [&](Interval<float>& field, Interval<float> inside,
                                Interval<float> outside) noexcept {
        const Interval<float> before = field;
        field = inside;
        CHECK(type.ValidatePlacement());
        field = outside;
        CHECK(PlacementRejected(type));
        field = Interval<float>(20.0f, 10.0f);
        CHECK(PlacementRejected(type));
        field = Interval<float>(1.0f, nan);
        CHECK(PlacementRejected(type));
        field = before;
    };
    const Interval<float> smallScale(0.001f, 0.001f);
    const Interval<float> noScale(0.0f, 1.0f);
    checkRange(type.scaleX, smallScale, noScale);
    checkRange(type.scaleY, smallScale, noScale);
    checkRange(type.scaleZ, smallScale, noScale);
    checkRange(type.groundSlopeAngle, Interval<float>(0.0f, 359.0f), Interval<float>(-1.0f, 5.0f));
    checkRange(type.height, Interval<float>(-1.0e6f, 1.0e6f), Interval<float>(nan, 0.0f));
    checkRange(type.zOffset, Interval<float>(-9.0f, -9.0f), Interval<float>(nan, 0.0f));

    for (const int32 wrong : {0, -1, FoliageType::MaxAverageNormalSamples + 1}) {
        type.averageNormalSampleCount = wrong;
        CHECK(PlacementRejected(type));
    }

    type.averageNormalSampleCount = 1;
    CHECK(type.ValidatePlacement());
    type.collisionScale = Vec3d(1.0, -0.1, 1.0);
    CHECK(PlacementRejected(type));
    type.collisionScale = Vec3d(0.0, 2.0, 1.0);
    CHECK(type.ValidatePlacement());
    type.scaling = static_cast<FoliageScaling>(5);
    CHECK(PlacementRejected(type));
}
#endif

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
