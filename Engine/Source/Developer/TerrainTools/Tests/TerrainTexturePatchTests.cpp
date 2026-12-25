// 텍스처 패치의 시험이다(Docs/Design/Terrain 15.5절, 15.7절 — 에디터 데이터 빌드): 감쇠의 식,
// 놓이는 자리와 bilinear, 섞기, 높이 부호화, 도는 패치, 텍스처 변환, 칠 layer와 구멍, alpha
// 텍스처, 다시 가져온 텍스처, 읽지 못한 텍스처, 합성 읽기와 Collapse All, 없는 칠 layer의 알림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainTexturePatchShape.h>
#include <TestSupport/Test.h>

#include "TerrainTexturePatchTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::texture_patch_tests_file {

namespace {

constexpr TerrainMergeKind TextureBoth = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;
constexpr double TextureTolerance = 1.0e-6;
constexpr Vec2d TextureCenter{20.0, 20.0};
constexpr IntVec2 TextureTwo{2, 2};
constexpr IntVec2 TextureThree{3, 3};

bool TextureNear(double left, double right) noexcept {
    return math::Abs(left - right) <= TextureTolerance;
}

// 양자화한 값이 한 칸 안에서 같은지다.
bool TextureNearStep(int32 left, int32 right) noexcept {
    return math::Abs(left - right) <= 1;
}

// 텍스처를 쓰는 장면이다. 칠 layer 이름 Grass와 Rock이 있다.
struct TextureScene {
    explicit TextureScene(bool painted = false) noexcept
        : ops(OpsLayerCount, painted, true, true, nullptr, Targets), patches(ops),
          ready(patches.Prepare()) {
        if (ready) {
            ops.Subsystem().SetPatchImages(&images);
            patches.Merge(base, holes);
        }
    }

    ~TextureScene() {
        if (ready) {
            ops.Subsystem().SetPatchImages(nullptr);
        }
    }

    World& GetWorld() noexcept {
        return patches.GetWorld();
    }

    Name Paint(const char* name) noexcept {
        auto made = ops.fixture.names.TryIntern(name);
        CHECK(made);
        return made ? made.Value() : Name{};
    }

    // 다시 병합한 정점 (x, y)의 높이다.
    int32 HeightAt(int32 x, int32 y) const noexcept {
        return merged[static_cast<usize>(y) * PatchWidth + static_cast<usize>(x)];
    }

    int32 BaseAt(int32 x, int32 y) const noexcept {
        return base[static_cast<usize>(y) * PatchWidth + static_cast<usize>(x)];
    }

    void Merge() noexcept {
        patches.Merge(merged, holes);
    }

    // layer의 병합 weight를 out에 읽는다(두 칸).
    void ReadWeights(const AssetId& layer, Array<uint8>& out) noexcept {
        REQUIRE(out.TryResize(PatchBothCount));
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(GetWorld(), OpsTerrainGuid(), sink);
        REQUIRE(edit);
        REQUIRE(edit.Value().Data().ReadMergedWeights(layer, PatchBoth, out.View()));
    }

    // 지금의 패치를 모아 use(TerrainPatchSet&)에 넘긴다.
    template <class Use>
    void Collect(Use&& use) noexcept {
        const TerrainInfo* const info = ops.Subsystem().FindInfo(OpsTerrainGuid());
        REQUIRE(info != nullptr);
        auto set = TerrainPatchSet::Collect(GetWorld(), *info);
        REQUIRE(set);
        use(set.Value());
    }

    static constexpr OpsTargetLayer Targets[] = {{.name = "Grass", .layerInfo = OpsGrass},
                                                 {.name = "Rock", .layerInfo = OpsRock}};

    PatchTestImages images;
    OpsScene ops;
    PatchPlacer patches;
    Array<uint16> base{TerrainAllocator()};
    Array<uint16> merged{TerrainAllocator()};
    Array<uint8> holes{TerrainAllocator()};
    bool ready = false;
};

} // namespace

// 안쪽은 1이고 가장자리의 감쇠 거리 안에서 cos²으로 준다. 변에 놓인 정점은 안쪽이다. 짧은 변의
// 반을 넘는 감쇠는 가운데를 낮춘다.
TEST(TerrainTools_TexturePatchShape) {
    TerrainTexturePatchShape shape;
    shape.uv = TerrainPatchUvMapping{Vec2d(0.0, 0.0), Vec2d(0.1, 0.0), Vec2d(0.0, 0.1)};
    shape.size = Vec2d(10.0, 10.0);
    CHECK(shape.AlphaAt(0, 5) == 1.0);
    CHECK(shape.AlphaAt(-1, 5) == 0.0);
    CHECK(shape.AlphaAt(11, 5) == 0.0);
    shape.falloff = 2.0;
    CHECK(shape.AlphaAt(0, 5) == 0.0);
    CHECK(TextureNear(shape.AlphaAt(1, 5), 0.5));
    CHECK(TextureNear(shape.AlphaAt(5, 5), 1.0));
    // 모서리는 둥글다: 두 변에서 감쇠의 반만큼 떨어졌으면 √0.5다.
    const double corner = math::Cos(math::Sqrt(0.5) * math::HalfPi<double>);
    CHECK(TextureNear(shape.AlphaAt(1, 1), corner * corner));
    shape.falloff = 20.0;
    CHECK(TextureNear(shape.AlphaAt(5, 5), 0.25));

    shape.falloff = 2.0;
    shape.isRectangle = false;
    CHECK(TextureNear(shape.AlphaAt(5, 5), 1.0));
    CHECK(TextureNear(shape.AlphaAt(9, 5), 0.5));
    CHECK(shape.AlphaAt(10, 5) == 0.0);
    CHECK(shape.AlphaAt(1, 1) == 0.0);

    // 테두리(반 texel)는 바꾸지 않는다.
    shape.falloff = 0.0;
    shape.isRectangle = true;
    shape.border = Vec2d(0.2, 0.0);
    CHECK(shape.AlphaAt(1, 5) == 0.0);
    CHECK(shape.AlphaAt(2, 5) == 1.0);
}

// 끝 texel의 가운데가 사각형의 변에 놓이고 그 사이는 고르게 섞인다. 섞기 방식마다 아래 높이와
// 합친다.
TEST(TerrainTools_TexturePatchHeights) {
    const float values[] = {0.0f, 100.0f, 200.0f, 300.0f, 400.0f, 500.0f, 600.0f, 700.0f, 800.0f};
    const TerrainPatchBlendMode modes[] = {TerrainPatchBlendMode::AlphaBlend,
                                           TerrainPatchBlendMode::Additive,
                                           TerrainPatchBlendMode::Min, TerrainPatchBlendMode::Max};
    const uint8 flags[] = {TerrainAlphaCodec::FlagAlphaBlend, TerrainAlphaCodec::FlagAdditive,
                           TerrainAlphaCodec::FlagMin, TerrainAlphaCodec::FlagMax};
    for (usize mode = 0; mode < 4; ++mode) {
        TextureScene scene;
        REQUIRE(scene.ready);
        scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureThree, values);
        REQUIRE(!AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                                 [&](TerrainTexturePatch& patch) noexcept {
                                     UsePatchHeights(patch);
                                     CHECK(patch.SetBlendMode(modes[mode]));
                                 })
                     .IsNull());
        scene.Merge();
        const double step = static_cast<double>(TerrainHeightCodec::InverseHeightScale) /
                            scene.patches.frame.scale.z;
        usize wrong = 0;
        for (int32 y = 0; y < OpsSide; ++y) {
            for (int32 x = 0; x < PatchWidth; ++x) {
                const bool isInside = x >= 10 && x <= 30 && y >= 10 && y <= 30;
                // 값이 x마다 10, y마다 30씩 고르게 는다.
                const double value = (x - 10) * 10.0 + (y - 10) * 30.0;
                const int32 height = math::RoundToInt32(PatchLow + value * step);
                const uint16 before = static_cast<uint16>(scene.BaseAt(x, y));
                const int32 wanted =
                    isInside ? TerrainMerge::BlendHeight(before, static_cast<uint16>(height),
                                                         TerrainAlphaCodec::Pack(1.0f, flags[mode]),
                                                         TerrainHeightBlendMode::AlphaBlend, 1.0f)
                             : before;
                wrong += TextureNearStep(scene.HeightAt(x, y), wanted) ? 0 : 1;
            }
        }

        CHECK(wrong == 0);
        CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
    }
}

// 부호화와 0의 뜻, 컴포넌트의 scale Z대로 텍스처 값이 높이가 된다.
TEST(TerrainTools_TexturePatchEncodings) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const double step =
        static_cast<double>(TerrainHeightCodec::InverseHeightScale) / scene.patches.frame.scale.z;
    const auto origin = scene.patches.frame.TryInverseTransformPoint(Vec3d::Zero());
    REQUIRE(origin);
    const double world =
        TerrainHeightCodec::MidValue + origin.Value().z * TerrainHeightCodec::InverseHeightScale;

    struct Case {
        TerrainPatchHeightEncoding encoding;
        TerrainPatchZeroHeight zero;
        bool appliesScale;
        float value;
        double wanted;
    };

    // 컴포넌트의 scale Z는 2다.
    const Case cases[] = {
        {TerrainPatchHeightEncoding::WorldUnits, TerrainPatchZeroHeight::PatchZ, false, 250.0f,
         PatchLow + 250.0 * step},
        {TerrainPatchHeightEncoding::WorldUnits, TerrainPatchZeroHeight::PatchZ, true, 250.0f,
         PatchLow + 500.0 * step},
        {TerrainPatchHeightEncoding::WorldUnits, TerrainPatchZeroHeight::TerrainZ, false, 250.0f,
         TerrainHeightCodec::DefaultHeight + 250.0 * step},
        {TerrainPatchHeightEncoding::WorldUnits, TerrainPatchZeroHeight::WorldZero, false, 250.0f,
         world + 250.0 * step},
        {TerrainPatchHeightEncoding::ZeroToOne, TerrainPatchZeroHeight::PatchZ, false, 0.75f,
         PatchLow + 100.0 * step},
        {TerrainPatchHeightEncoding::NativePackedHeight, TerrainPatchZeroHeight::TerrainZ, false,
         34000.0f, 34000.0},
        {TerrainPatchHeightEncoding::NativePackedHeight, TerrainPatchZeroHeight::TerrainZ, true,
         34000.0f, 2.0 * 34000.0 - TerrainHeightCodec::DefaultHeight},
        {TerrainPatchHeightEncoding::NativePackedHeight, TerrainPatchZeroHeight::PatchZ, false,
         34000.0f, 34000.0 - TerrainHeightCodec::DefaultHeight + PatchLow},
    };
    const ObjectHandle placed = AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                                                [](TerrainTexturePatch& patch) noexcept {
                                                    Transform relative = patch.RelativeTransform();
                                                    relative.scale.z = 2.0;
                                                    CHECK(patch.SetRelativeTransform(relative));
                                                    UsePatchHeights(patch);
                                                });
    REQUIRE(!placed.IsNull());
    for (const Case& value : cases) {
        const float texels[] = {value.value, value.value, value.value, value.value};
        const bool isNative = value.encoding == TerrainPatchHeightEncoding::NativePackedHeight;
        scene.images.Set(PatchHeightMap,
                         isNative ? TerrainPatchImageChannel::PackedHeight
                                  : TerrainPatchImageChannel::Red,
                         TextureTwo, texels);
        CHECK(scene.GetWorld().With<TerrainTexturePatch>(
            placed, [&](TerrainTexturePatch& patch) noexcept {
                CHECK(patch.SetHeightEncoding(value.encoding));
                CHECK(patch.SetZeroHeightMeaning(value.zero));
                CHECK(patch.SetAppliesComponentZScale(value.appliesScale));
            }));
        scene.Merge();
        CHECK(TextureNearStep(scene.HeightAt(20, 20), math::RoundToInt32(value.wanted)));
    }
}

// 패치를 yaw로 돌리면 그림도 돈다. 기울인 것은 지형을 따른다.
TEST(TerrainTools_TexturePatchRotates) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float values[] = {0.0f, 100.0f, 200.0f, 300.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    const ObjectHandle placed =
        AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                        [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); });
    REQUIRE(!placed.IsNull());
    const double step =
        static_cast<double>(TerrainHeightCodec::InverseHeightScale) / scene.patches.frame.scale.z;
    // column과 row는 그림의 왼쪽 위 texel에서 오른쪽 아래 texel까지의 몫이다.
    const auto has = [&](int32 x, int32 y, double column, double row) noexcept {
        const double value = column * 100.0 + row * 200.0;
        return TextureNearStep(scene.HeightAt(x, y), math::RoundToInt32(PatchLow + value * step));
    };
    scene.Merge();
    CHECK(has(29, 20, 0.95, 0.5));
    CHECK(has(20, 29, 0.5, 0.95));
    for (const double pitch : {0.0, 30.0}) {
        CHECK(scene.GetWorld().With<TerrainTexturePatch>(
            placed, [&](TerrainTexturePatch& patch) noexcept {
                Transform relative = patch.RelativeTransform();
                relative.rotation = Rotator<double>(pitch, 90.0, 0.0).ToQuaternion();
                CHECK(patch.SetRelativeTransform(relative));
            }));
        scene.Merge();
        // 그림의 +x가 지형의 +y이고 그림의 +y가 지형의 −x다.
        CHECK(has(20, 29, 0.95, 0.5));
        CHECK(has(11, 20, 0.5, 0.95));
    }
}

// 텍스처 변환이 uv를 정한다(UE FLandscapeTexturePatchTextureTransform의 식).
TEST(TerrainTools_TexturePatchTextureTransform) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float values[] = {0.0f, 1.0f, 2.0f, 3.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    const ObjectHandle placed =
        AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                        [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); });
    REQUIRE(!placed.IsNull());
    const auto uvAt = [&](const TerrainPatchTextureTransform& transform) noexcept {
        CHECK(scene.GetWorld().With<TerrainTexturePatch>(
            placed, [&](TerrainTexturePatch& patch) noexcept {
                CHECK(patch.SetHeightTransform(transform));
            }));
        Vec2d uv;
        scene.Collect([&](TerrainPatchSet& set) noexcept {
            REQUIRE(set.PatchCount() == 1 && set.PatchAt(0).texture &&
                    set.PatchAt(0).texture->height);
            uv = set.PatchAt(0).texture->height->layer.value.uv.At(25, 20);
        });
        return uv;
    };
    const auto near = [](const Vec2d& left, const Vec2d& right) noexcept {
        return TextureNear(left.x, right.x) && TextureNear(left.y, right.y);
    };
    // 2 × 2 텍스처의 사각형은 폭의 두 배다: 정점 5칸이 1/8이다.
    constexpr double Eighth = 0.125;
    CHECK(near(uvAt({}), Vec2d(0.5 + Eighth, 0.5)));
    CHECK(near(uvAt({.scale = Vec2d(2.0, 0.5), .offset = Vec2d(0.25, -1.0)}),
               Vec2d((0.5 + Eighth) / 2.0 + 0.25, 0.0)));
    CHECK(near(uvAt({.rotation = 90.0f, .offset = {}}), Vec2d(-0.5, 0.5 + Eighth)));
    const double texture = 2.0 * PatchImageSpan * scene.patches.frame.scale.x;
    CHECK(near(uvAt({.useWorldUnitTiling = true, .scale = Vec2d(500.0, 500.0), .offset = {}}),
               Vec2d((0.5 + Eighth) * texture / 500.0, 0.5 * texture / 500.0)));

    const Vec3d world = scene.patches.frame.TransformPoint(Vec3d(25.0, 20.0, 0.0));
    CHECK(near(uvAt({.useWorldUnitTiling = true,
                     .useWorldPosition = true,
                     .scale = Vec2d(500.0, 250.0),
                     .offset = Vec2d(10.0, 0.0)}),
               Vec2d((world.x - 10.0) / 500.0 - 0.5, world.y / 250.0 - 0.5)));
    CHECK(near(uvAt({.useWorldPosition = true, .rotation = 90.0f, .offset = {}}),
               Vec2d((world.y - texture / 2.0) / texture, -(world.x - texture / 2.0) / texture)));
    // 0인 scale은 아주 작은 값으로 보고, 유한하지 않으면 받지 않는다.
    CHECK(uvAt({.scale = Vec2d(0.0, 1.0), .offset = {}}).IsFinite());
}

// weight 패치는 이름의 칠 layer와 구멍을 칠한다. 같은 layer의 뒤엣것, 소스가 없는 것, 지형에
// 없는 이름은 아무것도 하지 않고, 없는 이름은 검사가 알린다.
TEST(TerrainTools_TexturePatchWeights) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float full[] = {1.0f, 1.0f, 1.0f, 1.0f};
    const float half[] = {0.5f, 0.5f, 0.5f, 0.5f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, full);
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Green, TextureTwo, half);
    const auto weight = [&](Name name, TerrainPatchTextureChannel channel) noexcept {
        TerrainWeightPatch made(TerrainAllocator());
        made.layerName = name;
        made.source = TerrainPatchSourceKind::TextureAsset;
        made.texture = PatchTextureRef(PatchHeightMap);
        made.channel = channel;
        return made;
    };
    const ObjectHandle placed = AddTexturePatch(
        scene.patches, TextureCenter, PatchLow, [&](TerrainTexturePatch& patch) noexcept {
            Array<TerrainWeightPatch> list(TerrainAllocator());
            REQUIRE(
                list.TryPushBack(weight(scene.Paint("Grass"), TerrainPatchTextureChannel::Red)));
            REQUIRE(
                list.TryPushBack(weight(scene.Paint("Grass"), TerrainPatchTextureChannel::Green)));
            TerrainWeightPatch none = weight(scene.Paint("Rock"), TerrainPatchTextureChannel::Red);
            none.source = TerrainPatchSourceKind::None;
            REQUIRE(list.TryPushBack(Move(none)));
            REQUIRE(list.TryPushBack(weight(scene.Paint("Rock"), TerrainPatchTextureChannel::Red)));
            TerrainWeightPatch hole = weight(Name{}, TerrainPatchTextureChannel::Green);
            hole.editVisibility = true;
            REQUIRE(list.TryPushBack(Move(hole)));
            CHECK(patch.SetWeightPatches(list));
        });
    REQUIRE(!placed.IsNull());
    scene.Merge();
    CHECK(OpsSameHeights(scene.base, scene.merged));
    Array<uint8> grass(TerrainAllocator());
    scene.ReadWeights(OpsGrass, grass);
    const usize inside = static_cast<usize>(20) * PatchWidth + 20;
    const usize outside = static_cast<usize>(5) * PatchWidth + 5;
    CHECK(TextureNearStep(grass[inside], 255) && grass[outside] == 0);
    CHECK(TextureNearStep(scene.holes[inside], 128) && scene.holes[outside] == 0);
    scene.Collect([](TerrainPatchSet& set) noexcept {
        REQUIRE(set.PatchCount() == 1);
        CHECK(!set.AffectsHeights(0));
        REQUIRE(set.PaintLayers(0).Size() == 2);
        CHECK(set.PaintLayers(0)[0] == OpsGrass);
        CHECK(set.PaintLayers(0)[1] == EngineTerrainHoleLayerId);
    });
    auto problem = TerrainPatchBinding::Check(scene.GetWorld(), placed);
    CHECK(problem && problem.Value() == TerrainPatchProblem::None);

    CHECK(scene.GetWorld().With<TerrainTexturePatch>(
        placed, [&](TerrainTexturePatch& patch) noexcept {
            Array<TerrainWeightPatch> list(TerrainAllocator());
            REQUIRE(list.TryPushBack(weight(scene.Paint("Lava"), TerrainPatchTextureChannel::Red)));
            CHECK(patch.SetWeightPatches(list));
        }));
    problem = TerrainPatchBinding::Check(scene.GetWorld(), placed);
    CHECK(problem && problem.Value() == TerrainPatchProblem::PaintLayerMissing);
    CHECK(!IsTerrainPatchBindingProblem(TerrainPatchProblem::PaintLayerMissing));
    CHECK(IsTerrainPatchBindingProblem(TerrainPatchProblem::LayerMissing));
    CHECK(scene.patches.Collected() == 0);
    CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
}

// alpha 텍스처는 감쇠와 곱한다. 값 텍스처의 channel도 쓸 수 있다. 고르지 않은 alpha 에셋은 1이고,
// weight 패치는 자기 alpha와 섞기 방식을 가질 수 있다.
TEST(TerrainTools_TexturePatchAlpha) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float flat[] = {0.0f, 0.0f, 0.0f, 0.0f};
    const float half[] = {0.5f, 0.5f, 0.5f, 0.5f};
    const float ramp[] = {0.0f, 1.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, flat);
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Alpha, TextureTwo, half);
    scene.images.Set(PatchAlphaMap, TerrainPatchImageChannel::Green, IntVec2{2, 1}, ramp);
    const ObjectHandle placed =
        AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                        [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); });
    REQUIRE(!placed.IsNull());

    struct Case {
        TerrainPatchAlphaSourceKind source;
        AssetId texture;
        TerrainPatchTextureChannel channel;
        double wanted;
    };

    const Case cases[] = {
        {TerrainPatchAlphaSourceKind::None, {}, TerrainPatchTextureChannel::Alpha, 1.0},
        {TerrainPatchAlphaSourceKind::SourceTextureChannel,
         {},
         TerrainPatchTextureChannel::Alpha,
         0.5},
        {TerrainPatchAlphaSourceKind::TextureAsset, {}, TerrainPatchTextureChannel::Green, 1.0},
        // 사각형은 값 텍스처(2 × 2)의 것이다: uv 0.625에서 0과 1 사이 0.75다.
        {TerrainPatchAlphaSourceKind::TextureAsset, PatchAlphaMap,
         TerrainPatchTextureChannel::Green, 0.75},
    };
    for (const Case& value : cases) {
        CHECK(scene.GetWorld().With<TerrainTexturePatch>(
            placed, [&](TerrainTexturePatch& patch) noexcept {
                TerrainPatchAlphaSettings alpha(TerrainAllocator());
                alpha.source = value.source;
                alpha.texture = PatchTextureRef(value.texture);
                alpha.channel = value.channel;
                CHECK(patch.SetHeightAlpha(alpha));
            }));
        scene.Merge();
        const double before = scene.BaseAt(25, 20);
        const double wanted = before + (PatchLow - before) * value.wanted;
        CHECK(TextureNearStep(scene.HeightAt(25, 20), math::RoundToInt32(wanted)));
    }

    CHECK(scene.GetWorld().With<TerrainTexturePatch>(
        placed, [&](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetWeightBlendMode(TerrainPatchBlendMode::Max));
            Array<TerrainWeightPatch> list(TerrainAllocator());
            for (const bool overrides : {false, true}) {
                TerrainWeightPatch made(TerrainAllocator());
                made.layerName = scene.Paint(overrides ? "Rock" : "Grass");
                made.source = TerrainPatchSourceKind::TextureAsset;
                made.texture = PatchTextureRef(PatchHeightMap);
                made.overrideAlpha = overrides;
                made.alpha.source = TerrainPatchAlphaSourceKind::SourceTextureChannel;
                made.overrideBlendMode = overrides;
                made.blendMode = TerrainPatchBlendMode::Additive;
                REQUIRE(list.TryPushBack(Move(made)));
            }

            CHECK(patch.SetWeightPatches(list));
        }));
    scene.Collect([](TerrainPatchSet& set) noexcept {
        REQUIRE(set.PatchCount() == 1 && set.PatchAt(0).texture);
        const TerrainPatchWeightTexture* const grass = set.PatchAt(0).texture->FindWeight(OpsGrass);
        const TerrainPatchWeightTexture* const rock = set.PatchAt(0).texture->FindWeight(OpsRock);
        REQUIRE(grass != nullptr && rock != nullptr);
        CHECK(!grass->layer.alpha && grass->layer.blendFlags == TerrainAlphaCodec::FlagMax);
        CHECK(rock->layer.alpha && rock->layer.blendFlags == TerrainAlphaCodec::FlagAdditive);
    });
}

// 고른 텍스처가 없거나 크기나 scale이 0이면 지형을 바꾸지 않고 텍스처도 묻지 않는다.
TEST(TerrainTools_TexturePatchWithoutEffect) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float values[] = {500.0f, 500.0f, 500.0f, 500.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    const ObjectHandle placed =
        AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                        [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); });
    REQUIRE(!placed.IsNull());
    CHECK(scene.patches.Collected() == 1);
    const usize asked = scene.images.describeCount;
    const auto isIgnored = [&](auto&& write, auto&& restore) noexcept {
        CHECK(scene.GetWorld().With<TerrainTexturePatch>(placed, write));
        const bool ignored = scene.patches.Collected() == 0;
        CHECK(scene.images.describeCount == asked);
        CHECK(scene.GetWorld().With<TerrainTexturePatch>(placed, restore));
        return ignored;
    };
    CHECK(isIgnored(
        [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightSource(TerrainPatchSourceKind::None));
        },
        [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightSource(TerrainPatchSourceKind::TextureAsset));
        }));
    CHECK(isIgnored(
        [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightTexture(PatchTextureRef({})));
        },
        [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightTexture(PatchTextureRef(PatchHeightMap)));
        }));
    Vec2d coverage;
    CHECK(isIgnored(
        [&](TerrainTexturePatch& patch) noexcept {
            coverage = patch.UnscaledCoverage();
            CHECK(patch.SetUnscaledCoverage(Vec2d(0.0, coverage.y)));
        },
        [&](TerrainTexturePatch& patch) noexcept { CHECK(patch.SetUnscaledCoverage(coverage)); }));
    Transform relative;
    CHECK(isIgnored(
        [&](TerrainTexturePatch& patch) noexcept {
            relative = patch.RelativeTransform();
            Transform flat = relative;
            flat.scale.x = 0.0;
            CHECK(patch.SetRelativeTransform(flat));
        },
        [&](TerrainTexturePatch& patch) noexcept { CHECK(patch.SetRelativeTransform(relative)); }));
    CHECK(scene.patches.Collected() == 1);
}

// 텍스처의 내용이 바뀌면 병합할 것이 생기고, 병합하면 새 값이다. 풀기는 병합에서만 한다.
TEST(TerrainTools_TexturePatchFollowsTexture) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float low[] = {0.0f, 0.0f, 0.0f, 0.0f};
    const float high[] = {300.0f, 300.0f, 300.0f, 300.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, low);
    REQUIRE(!AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                             [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); })
                 .IsNull());
    scene.Merge();
    CHECK(TextureNearStep(scene.HeightAt(20, 20), PatchLow));
    ContentHash state;
    const usize found = scene.images.findCount;
    const auto readState = [&]() noexcept {
        scene.Collect([&](TerrainPatchSet& set) noexcept {
            REQUIRE(set.PatchCount() == 1);
            state = set.PatchAt(0).heightState;
            CHECK(set.PatchAt(0).weightState == ContentHash{});
        });
        return state;
    };
    const ContentHash before = readState();
    CHECK(before != ContentHash{} && readState() == before);
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, high);
    CHECK(readState() != before);
    CHECK(scene.images.findCount == found);
    scene.Merge();
    CHECK(scene.HeightAt(20, 20) > PatchLow + 1);
}

// 텍스처를 읽지 못하면 닿는 component만 실패하고 예약과 앞의 결과가 남는다. 다른 component는
// 병합된다. 알림은 텍스처마다 한 번이다. 다시 읽히면 이어서 병합한다.
TEST(TerrainTools_TexturePatchUnreadable) {
    TextureScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const float values[] = {300.0f, 300.0f, 300.0f, 300.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    REQUIRE(!AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                             [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); })
                 .IsNull());
    OpsPaintTable paintLayers;
    const auto process = [&]() noexcept {
        CHECK(scene.ops.Subsystem().RequestFullMerge(OpsTerrainGuid(), TextureBoth));
        return TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers,
                                          TerrainTestCollision(), world.Access(), {});
    };
    // 물을 수 있지만 풀지 못하는 것과, 물을 수도 없는 것이다.
    for (const bool isDescribed : {true, false}) {
        (isDescribed ? scene.images.findError : scene.images.describeError) =
            ErrorCode::CorruptData;
        const usize warnings = scene.ops.logs.ToolWarnings();
        auto merged = process();
        CHECK(!merged && merged.Error() == ErrorCode::CorruptData);
        CHECK(scene.ops.logs.ToolWarnings() == warnings + 1);
        TerrainMergeBatch batch;
        REQUIRE(scene.ops.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
        CHECK(batch.full == TerrainMergeKind::None);
        REQUIRE(batch.components.Size() == 1);
        CHECK(batch.components[0].component == scene.ops.component);
        CHECK(batch.components[0].kind == TerrainMergeKind::Heightmap);
        scene.patches.Read(scene.merged, scene.holes);
        CHECK(OpsSameHeights(scene.base, scene.merged));
        scene.images.findError = ErrorCode::None;
        scene.images.describeError = ErrorCode::None;
    }

    REQUIRE(process());
    scene.patches.Read(scene.merged, scene.holes);
    CHECK(!OpsSameHeights(scene.base, scene.merged));

    // 텍스처를 잃은 패치는 병합한 상태 그대로로 본다: 여는 것만으로 다시 병합하지 않는다.
    const auto compare = [&]() noexcept {
        TerrainMergeKind kinds = TerrainMergeKind::None;
        scene.Collect([&](TerrainPatchSet& set) noexcept {
            auto level = world.GetActorLevel(scene.ops.owner);
            REQUIRE(level);
            CHECK(world.With<TerrainComponent>(
                scene.ops.component, [&](TerrainComponent& component) noexcept {
                    REQUIRE(component.EditData() != nullptr);
                    kinds = set.CompareRows(IntVec2(0, 0), level.Value(),
                                            component.EditData()->merged.patches.View());
                }));
        });
        return kinds;
    };
    CHECK(compare() == TerrainMergeKind::None);
    scene.images.describeError = ErrorCode::NotFound;
    CHECK(compare() == TerrainMergeKind::None);
    scene.Collect([](TerrainPatchSet& set) noexcept {
        REQUIRE(set.PatchCount() == 1);
        CHECK(set.PatchAt(0).heightFailure == ErrorCode::NotFound);
        CHECK(set.PatchAt(0).weightFailure == ErrorCode::None);
    });
    // 소스가 없는 World에서도 조용히 빠지지 않는다.
    scene.ops.Subsystem().SetPatchImages(nullptr);
    auto merged = process();
    CHECK(!merged && merged.Error() == ErrorCode::NotReady);
}

// 숨긴 layer의 패치가 쓰는 텍스처와 닿지 않는 패치의 텍스처는 풀지 않는다.
TEST(TerrainTools_TexturePatchLoadsWhatItUses) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float values[] = {300.0f, 300.0f, 300.0f, 300.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    REQUIRE(!AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                             [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); })
                 .IsNull());
    REQUIRE(!AddTexturePatch(scene.patches, Vec2d(-500.0, 20.0), PatchLow,
                             [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); })
                 .IsNull());
    scene.patches.ChangePatchLayer([](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    scene.Merge();
    CHECK(scene.images.findCount == 0);
    CHECK(OpsSameHeights(scene.base, scene.merged));
    scene.patches.ChangePatchLayer([](TerrainEditLayer& layer) noexcept { layer.visible = true; });
    scene.Merge();
    CHECK(scene.images.findCount == 1);
}

// 합성 읽기와 Collapse All도 텍스처를 풀어 병합과 같은 값을 준다. 읽지 못하면 Collapse All은
// 아무것도 바꾸지 않는다.
TEST(TerrainTools_TexturePatchCombinedAndCollapsed) {
    TextureScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const float values[] = {0.0f, 100.0f, 200.0f, 300.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    REQUIRE(!AddTexturePatch(scene.patches, Vec2d(OpsQuads, 20.0), PatchLow,
                             [](TerrainTexturePatch& patch) noexcept {
                                 UsePatchHeights(patch);
                                 CHECK(patch.SetFalloff(300.0f));
                             })
                 .IsNull());
    scene.Merge();
    {
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        Array<uint16> read(TerrainAllocator());
        REQUIRE(read.TryResize(PatchBothCount));
        REQUIRE(edit.Value().ReadCombinedHeights(scene.patches.layer, PatchBoth, read.View()));
        CHECK(OpsSameHeights(read, scene.merged));
    }

    OpsPaintTable paintLayers;
    TerrainDiscardChangeSink sink;
    Array<Guid> before(TerrainAllocator());
    Array<Guid> after(TerrainAllocator());
    scene.ops.Order(before);
    scene.images.findError = ErrorCode::CorruptData;
    CHECK(!CollapseAllTerrainEditLayers(world, scene.ops.owner, paintLayers, sink));
    scene.ops.Order(after);
    CHECK(before.Size() == after.Size());
    scene.images.findError = ErrorCode::None;
    REQUIRE(CollapseAllTerrainEditLayers(world, scene.ops.owner, paintLayers, sink));
    const Array<uint16> wanted = Move(scene.merged);
    scene.merged = Array<uint16>(TerrainAllocator());
    scene.Merge();
    CHECK(OpsSameHeights(wanted, scene.merged));
}

} // namespace rocks::test::terrain_edit_layer_ops::texture_patch_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
