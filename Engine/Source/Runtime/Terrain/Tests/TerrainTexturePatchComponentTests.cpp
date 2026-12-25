// 텍스처 패치 컴포넌트와 텍스처 값의 시험이다(Docs/Design/Terrain 15.4절, 15.5절 — 에디터 데이터
// 빌드): 기본값, 값 바꾸기의 통지와 거절, 부호화를 고를 때의 기본값, bilinear와 되풀이.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageChannel.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::texture_patch_component_tests_file {

namespace {

constexpr AssetId ComponentTexture = AssetId{Guid{0x7465787061746368ull, 1}};

// 텍스처 패치 하나를 놓은 World다.
struct TexturePatchScene {
    TexturePatchScene() noexcept {
        if (!fixture.Ready()) {
            return;
        }

        auto actor = fixture.world->SpawnActor<Actor>();
        auto added = actor ? fixture.world->AddComponent<TerrainTexturePatch>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        ready = added.IsOk();
        patch = ready ? added.Value() : ObjectHandle{};
        serial = ready ? fixture.Subsystem()->PatchSerial() : 0;
    }

    // write의 결과가 성공이고 통지가 있었으면 참이다.
    template <class Write>
    bool Change(Write&& write) noexcept {
        CHECK(fixture.world->With<TerrainTexturePatch>(patch, write));
        const bool isNoted = fixture.Subsystem()->PatchSerial() != serial;
        serial = fixture.Subsystem()->PatchSerial();
        return isNoted;
    }

    TerrainTestWorld fixture;
    ObjectHandle patch{};
    uint64 serial = 0;
    bool ready = false;
};

} // namespace

// 고른 표시는 패치 자리의 빨간 네모다. 컴포넌트의 자리, 회전, 크기를 따르고 가려지지 않는다. 끈
// 패치에는 없다.
TEST(Terrain_TexturePatchSelectionLines) {
    constexpr double Near = 1.0e-6;
    TexturePatchScene scene;
    REQUIRE(scene.ready);
    ShapeLineList lines(TerrainAllocator());
    (void)scene.Change([&](TerrainTexturePatch& value) noexcept {
        CHECK(value.HasEditorSelectionLines());
        CHECK(value.SetUnscaledCoverage(Vec2d(200.0, 100.0)));
        // Yaw 90도: 로컬 +X가 world +Y로, 로컬 +Y가 world -X로 간다.
        const Quatd quarter =
            Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(90.0));
        CHECK(value.SetRelativeTransform(
            Transform(quarter, Vec3d(1000.0, 500.0, 30.0), Vec3d(2.0, 1.0, 1.0))));
        value.AppendEditorSelectionLines(lines);
    });
    const Vec3d corners[] = {
        {1050.0, 300.0, 30.0}, {1050.0, 700.0, 30.0}, {950.0, 700.0, 30.0}, {950.0, 300.0, 30.0}};
    REQUIRE(!lines.HasFailed() && lines.Lines().Size() == 4);
    for (usize index = 0; index < lines.Lines().Size(); ++index) {
        const ShapeLine& line = lines.Lines()[index];
        CHECK((line.start - corners[index]).Length() < Near);
        CHECK((line.end - corners[(index + 1) % 4]).Length() < Near);
        CHECK(line.color == Color::Red() && line.isForeground && line.thickness == 3.0f);
    }

    lines.Clear();
    (void)scene.Change([&](TerrainTexturePatch& value) noexcept {
        CHECK(value.SetPatchEnabled(false));
        value.AppendEditorSelectionLines(lines);
    });
    CHECK(lines.Lines().IsEmpty());
}

// 기본값은 UE와 같다. 값을 바꾸면 알리고, 같은 값이면 알리지 않는다. 맞지 않는 값은 받지 않는다.
TEST(Terrain_TexturePatchValues) {
    TexturePatchScene scene;
    REQUIRE(scene.ready);
    CHECK(!scene.Change([](TerrainTexturePatch& value) noexcept {
        CHECK(value.AsTexture() == &value && value.AsCircle() == nullptr);
        CHECK(value.UnscaledCoverage() == Vec2d(2000.0, 2000.0));
        CHECK(value.BlendMode() == TerrainPatchBlendMode::AlphaBlend);
        CHECK(value.FalloffMode() == TerrainPatchFalloffMode::RoundedRectangle);
        CHECK(value.Falloff() == 0.0f);
        CHECK(value.HeightSource() == TerrainPatchSourceKind::None);
        CHECK(value.HeightEncoding() == TerrainPatchHeightEncoding::WorldUnits);
        CHECK(value.ZeroInEncoding() == 0.0 && value.WorldSpaceScale() == 1.0);
        CHECK(value.ZeroHeightMeaning() == TerrainPatchZeroHeight::PatchZ);
        CHECK(value.AppliesComponentZScale() && value.WeightPatches().IsEmpty());
    }));
    for (const bool isNew : {true, false}) {
        CHECK(isNew == scene.Change([](TerrainTexturePatch& value) noexcept {
            CHECK(value.SetUnscaledCoverage(Vec2d(100.0, 200.0)));
        }));
        CHECK(isNew == scene.Change([](TerrainTexturePatch& value) noexcept {
            CHECK(value.SetFalloff(5.0f));
        }));
        CHECK(isNew == scene.Change([](TerrainTexturePatch& value) noexcept {
            CHECK(value.SetHeightSource(TerrainPatchSourceKind::TextureAsset));
        }));
        CHECK(isNew == scene.Change([](TerrainTexturePatch& value) noexcept {
            SoftObjectRef<Texture2D> texture(TerrainAllocator());
            CHECK(texture.TryAssign(ComponentTexture, StringView()));
            CHECK(value.SetHeightTexture(texture));
            CHECK(value.HeightTexture().asset == ComponentTexture);
        }));
        CHECK(isNew == scene.Change([](TerrainTexturePatch& value) noexcept {
            Array<TerrainWeightPatch> list(TerrainAllocator());
            TerrainWeightPatch hole(TerrainAllocator());
            hole.editVisibility = true;
            REQUIRE(list.TryPushBack(Move(hole)));
            CHECK(value.SetWeightPatches(list));
            CHECK(value.WeightPatches().Size() == 1);
        }));
    }

    CHECK(!scene.Change([](TerrainTexturePatch& value) noexcept {
        const double infinite = NumericLimits<double>::Max() * 2.0;
        CHECK(!value.SetUnscaledCoverage(Vec2d(-1.0, 1.0)));
        CHECK(!value.SetUnscaledCoverage(Vec2d(1.0, infinite)));
        CHECK(!value.SetFalloff(-1.0f));
        CHECK(!value.SetHeightEncodingValues(infinite, 1.0));
        CHECK(!value.SetHeightEncodingValues(0.0, infinite));
        TerrainPatchTextureTransform transform;
        transform.offset = Vec2d(infinite, 0.0);
        CHECK(!value.SetHeightTransform(transform));
        TerrainPatchAlphaSettings alpha(TerrainAllocator());
        alpha.transform = transform;
        CHECK(!value.SetHeightAlpha(alpha) && !value.SetWeightAlpha(alpha));
        Array<TerrainWeightPatch> list(TerrainAllocator());
        TerrainWeightPatch broken(TerrainAllocator());
        broken.transform = transform;
        REQUIRE(list.TryPushBack(Move(broken)));
        CHECK(!value.SetWeightPatches(list));
        CHECK(value.WeightPatches().Size() == 1 && value.WeightPatches()[0].editVisibility);
    }));
}

// 부호화를 고르면 0의 값과 범위가 그 기본값이 된다. NativePackedHeight는 두 값을 쓰지 않으므로
// 그대로 둔다. 편집으로 골라도 같다.
TEST(Terrain_TexturePatchEncodingDefaults) {
    TexturePatchScene scene;
    REQUIRE(scene.ready);
    World& world = *scene.fixture.world;
    const auto edit = [&](TerrainPatchHeightEncoding encoding, EditOrigin origin) noexcept {
        SystemAllocator allocator;
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<TerrainPatchHeightEncoding>::Id();
        value.signedInteger = static_cast<int64>(encoding);
        auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainTexturePatch>());
        PropertyPathBuffer path;
        REQUIRE(type && ParsePropertyPath(type.Value(), "heightEncoding", path));
        const ObjectHandle targets[] = {scene.patch};
        CHECK(EditField(world.Objects(), world.Access(), targets, path.View(), value,
                        EditChangeKind::Committed, origin));
    };
    const auto has = [&](double zero, double scale) noexcept {
        bool isSame = false;
        CHECK(
            world.With<TerrainTexturePatch>(scene.patch, [&](TerrainTexturePatch& value) noexcept {
                isSame = value.ZeroInEncoding() == zero && value.WorldSpaceScale() == scale;
            }));
        return isSame;
    };
    const auto set = [&](TerrainPatchHeightEncoding encoding) noexcept {
        CHECK(
            world.With<TerrainTexturePatch>(scene.patch, [&](TerrainTexturePatch& value) noexcept {
                CHECK(value.SetHeightEncoding(encoding));
            }));
    };
    set(TerrainPatchHeightEncoding::ZeroToOne);
    CHECK(
        has(TerrainTexturePatch::DefaultZeroToOneZero, TerrainTexturePatch::DefaultZeroToOneScale));
    CHECK(world.With<TerrainTexturePatch>(scene.patch, [](TerrainTexturePatch& value) noexcept {
        CHECK(value.SetHeightEncodingValues(0.25, 10.0));
    }));
    set(TerrainPatchHeightEncoding::ZeroToOne);
    CHECK(has(0.25, 10.0));
    set(TerrainPatchHeightEncoding::NativePackedHeight);
    CHECK(has(0.25, 10.0));
    edit(TerrainPatchHeightEncoding::WorldUnits, EditOrigin::User);
    CHECK(has(0.0, 1.0));
    edit(TerrainPatchHeightEncoding::ZeroToOne, EditOrigin::User);
    CHECK(
        has(TerrainTexturePatch::DefaultZeroToOneZero, TerrainTexturePatch::DefaultZeroToOneScale));
}

// texel 가운데는 그 값이고 사이는 고르게 섞인다. 0–1 밖은 되풀이한다.
TEST(Terrain_PatchImageSamples) {
    TerrainPatchImage image;
    CHECK(image.Sample(Vec2d(0.5, 0.5)) == 0.0);
    image.size = IntVec2(2, 2);
    for (const float value : {0.0f, 1.0f, 2.0f, 4.0f}) {
        REQUIRE(image.values.TryPushBack(value));
    }

    const auto has = [&](double x, double y, double value) noexcept {
        return math::Abs(image.Sample(Vec2d(x, y)) - value) < 1.0e-9;
    };
    CHECK(has(0.25, 0.25, 0.0) && has(0.75, 0.25, 1.0));
    CHECK(has(0.25, 0.75, 2.0) && has(0.75, 0.75, 4.0));
    CHECK(has(0.5, 0.25, 0.5) && has(0.5, 0.5, 1.75));
    // 변에서는 반대쪽 texel과 섞인다.
    CHECK(has(0.0, 0.25, 0.5) && has(1.0, 0.25, 0.5));
    for (const double turns : {-3.0, 1.0, 1000.0}) {
        CHECK(has(0.25 + turns, 0.75 - turns, 2.0));
    }

    CHECK(image.Sample(Vec2d(NumericLimits<double>::Max() * 2.0, 0.0)) == 0.0);
    CHECK(ToTerrainPatchImageChannel(TerrainPatchTextureChannel::Red) ==
          TerrainPatchImageChannel::Red);
    CHECK(ToTerrainPatchImageChannel(TerrainPatchTextureChannel::Luminance) ==
          TerrainPatchImageChannel::Luminance);
}

} // namespace rocks::test::texture_patch_component_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
