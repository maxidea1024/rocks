// 지형의 component 크기 바꾸기 시험이다(Docs/Design/Terrain 8.9.8절 TN7g1 — 에디터 데이터 빌드): 새
// 크기, 세 방식의 높이와 자리, 빈 칸, 칠 layer와 섞기 alpha, 옮기는 속성, 거부, 실패.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.generated.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::resize_tests_file {

namespace {

constexpr int32 ResizeOldQuads = PartsQuads;
constexpr double ResizeTolerance = 1.0e-6;
constexpr AssetId ResizeMaterial{Guid{0x526573697a65ull, 1}};

TerrainResize ResizeTo(int32 section, int32 sections, TerrainResizeMode mode) noexcept {
    return TerrainResize{.subsectionSizeQuads = section, .numSubsections = sections, .mode = mode};
}

// 크기를 바꾸고 장면이 새 지형을 가리키게 한다.
struct ResizeScene : SculptScene {
    using SculptScene::SculptScene;

    bool Resize(const TerrainResize& resize) noexcept {
        TerrainDiscardChangeSink discard;
        auto resized = ResizeTerrain(GetWorld(), guid, resize, discard);
        if (!resized || !GetWorld().Settle()) {
            return false;
        }

        owner = resized.Value();
        layers.Clear();
        auto read = GetWorld().With<Terrain>(owner, [&](Terrain& terrain) noexcept {
            guid = terrain.terrainGuid;
            for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
                (void)handles.TryPushBack(terrain.editLayers[index]);
            }
        });
        for (const ObjectHandle handle : handles) {
            (void)GetWorld().With<TerrainEditLayer>(handle, [&](TerrainEditLayer& layer) noexcept {
                (void)layers.TryPushBack(layer.guid);
            });
        }

        handles.Clear();
        return read && !layers.IsEmpty();
    }

    // 정점 (0, 0)의 world 자리다.
    Vec3d Origin() noexcept {
        const Optional<Transform> frame = Subsystem().TerrainToWorld(guid);
        CHECK(frame);
        return frame ? frame->TransformPoint(Vec3d::Zero()) : Vec3d::Zero();
    }

    Vec3d Scale() noexcept {
        const Optional<Transform> frame = Subsystem().TerrainToWorld(guid);
        CHECK(frame);
        return frame ? frame->scale : Vec3d::Zero();
    }

    TerrainResizeRefusal Refusal(const TerrainResize& resize) noexcept {
        auto refusal = CheckTerrainResize(GetWorld(), guid, resize);
        CHECK(refusal);
        return refusal ? refusal.Value() : TerrainResizeRefusal::None;
    }

    // 새 지형의 edit layer GUID다(아래가 0번).
    Array<Guid> layers{TerrainAllocator()};

private:
    Array<ObjectHandle> handles{TerrainAllocator()};
};

bool ResizeNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= ResizeTolerance;
}

uint16 ResizeOldHeight(int32 x, int32 y, int32 lastX, int32 lastY) noexcept {
    return PartsHeight(static_cast<usize>(math::Clamp(x, 0, lastX)),
                       static_cast<usize>(math::Clamp(y, 0, lastY)));
}

// 지형이 바뀐 알림을 적는다.
struct ReplacementNotes {
    explicit ReplacementNotes(ResizeScene& target) noexcept : scene(target) {
        auto added =
            scene.Subsystem().OnTerrainReplaced().TryAddRaw(this, &ReplacementNotes::Receive);
        CHECK(added);
        handle = added ? added.Value() : DelegateHandle{};
    }

    ~ReplacementNotes() {
        CHECK(scene.Subsystem().OnTerrainReplaced().Remove(handle));
    }

    void Receive(const TerrainReplacement& change) noexcept {
        ++calls;
        last = change;
        const TerrainInfo* const info = scene.Subsystem().FindInfo(change.newTerrain);
        componentsThen = info != nullptr ? info->ComponentCount() : 0;
    }

    ResizeScene& scene;
    DelegateHandle handle{};
    TerrainReplacement last;
    usize componentsThen = 0;
    uint32 calls = 0;
};

} // namespace

// 바꾼 뒤에 한 번 알린다. 그때 새 지형의 칸이 모두 있다. 거부한 크기는 알리지 않는다.
TEST(Terrain_ResizeTellsReplacement) {
    ResizeScene scene(2, 2, true);
    REQUIRE(scene.ready);
    ReplacementNotes notes(scene);
    const Guid first = scene.guid;
    CHECK(!scene.Resize(ResizeTo(7, 3, TerrainResizeMode::Expand)));
    CHECK(notes.calls == 0);
    REQUIRE(scene.Resize(ResizeTo(15, 1, TerrainResizeMode::Expand)));
    CHECK(notes.calls == 1);
    CHECK(notes.last.oldTerrain == first && notes.last.newTerrain == scene.guid);
    CHECK(notes.componentsThen == PartsInfo(scene.GetWorld(), scene.guid)->ComponentCount());

    // 잇달아 바꾸면 앞의 새 지형이 다음의 옛 지형이다.
    const Guid second = scene.guid;
    REQUIRE(scene.Resize(ResizeTo(7, 1, TerrainResizeMode::Expand)));
    CHECK(notes.calls == 2);
    CHECK(notes.last.oldTerrain == second && notes.last.newTerrain == scene.guid);
}

TEST(Terrain_ResizeSizing) {
    TerrainSizing current;
    current.subsectionSizeQuads = 63;
    current.numSubsections = 1;
    current.componentCountX = 5;
    current.componentCountY = 1;
    const TerrainSizing expanded = ResizeTo(63, 2, TerrainResizeMode::Expand).Apply(current);
    CHECK(expanded.componentCountX == 3 && expanded.componentCountY == 1);
    CHECK(expanded.ComponentSizeQuads() == 126);
    const TerrainSizing clipped = ResizeTo(63, 2, TerrainResizeMode::Clip).Apply(current);
    // 하나보다 작아지지 않는다.
    CHECK(clipped.componentCountX == 2 && clipped.componentCountY == 1);
    const TerrainSizing exact = ResizeTo(63, 1, TerrainResizeMode::Expand).Apply(current);
    CHECK(exact.componentCountX == 5 && exact.componentCountY == 1);
    const TerrainSizing resampled = ResizeTo(255, 2, TerrainResizeMode::Resample).Apply(current);
    CHECK(resampled.componentCountX == 5 && resampled.componentCountY == 1);
}

// 넓히면 정점의 높이와 world 자리가 그대로고, 더한 가장자리는 옛 가장자리를 잇는다.
TEST(Terrain_ResizeExpandKeepsVertices) {
    // 14 × 21 quad를 15 quad component로 나눈다.
    ResizeScene scene(2, 3, true);
    REQUIRE(scene.ready);
    const Guid oldGuid = scene.guid;
    const Guid oldLayer = scene.base;
    const Optional<Transform> before = scene.Subsystem().TerrainToWorld(oldGuid);
    REQUIRE(before);
    REQUIRE(scene.Resize(ResizeTo(15, 1, TerrainResizeMode::Expand)));
    CHECK(scene.guid != oldGuid && scene.Subsystem().InfoCount() == 1);
    REQUIRE(scene.layers.Size() == 1);
    CHECK(scene.layers[0] != oldLayer);
    const TerrainInfo* info = PartsInfo(scene.GetWorld(), scene.guid);
    REQUIRE(info != nullptr);
    CHECK(info->ComponentCount() == 2 && info->CollisionComponentCount() == 2);
    CHECK(info->ComponentSizeQuads() == 15);
    // floor((14 − 15) / 2) = −1, floor((21 − 30) / 2) = −5다.
    constexpr IntVec2 Offset(-1, -5);
    CHECK(ResizeNear(scene.Origin(), before->TransformPoint(Vec3d(Offset.x, Offset.y, 0.0))));
    CHECK(ResizeNear(scene.Scale(), before->scale));
    for (int32 y = 0; y <= 30; ++y) {
        for (int32 x = 0; x <= 15; ++x) {
            REQUIRE(scene.LayerHeight(scene.layers[0], x, y) ==
                    ResizeOldHeight(x + Offset.x, y + Offset.y, 14, 21));
        }
    }

    // 예약한 전체 병합이 새 지형을 채운다.
    CHECK(scene.Subsystem().HasMergeRequests(scene.guid));
    REQUIRE(PartsMerge(scene.GetWorld(), scene.guid));
    CHECK(scene.MergedHeight(5, 9) == ResizeOldHeight(4, 4, 14, 21));
    CHECK(scene.logs.ToolErrors() == 0 && scene.logs.ToolWarnings() == 0);
}

// 데이터를 저장하지 않는 layer는 객체만 옮긴다. 저장하는 layer의 높이는 그것이 없을 때와 같다.
TEST(Terrain_ResizeKeepsPatchLayers) {
    ResizeScene scene(2, 3, true);
    REQUIRE(scene.ready);
    TerrainSettings settings(TerrainAllocator());
    TerrainDiscardChangeSink discard;
    REQUIRE(CreateTerrainEditLayer(scene.GetWorld(), scene.owner,
                                   ObjectTypeIdOf<TerrainPatchLayer>(), Name{}, settings, discard));
    REQUIRE(scene.Resize(ResizeTo(15, 1, TerrainResizeMode::Expand)));
    REQUIRE(scene.layers.Size() == 2);
    bool storesData[2] = {};
    CHECK(scene.GetWorld().With<Terrain>(scene.owner, [&](Terrain& terrain) noexcept {
        for (usize index = 0; index < 2; ++index) {
            CHECK(scene.GetWorld().With<TerrainEditLayer>(
                terrain.editLayers[index], [&](TerrainEditLayer& layer) noexcept {
                    storesData[index] = layer.NeedsPersistentTextures();
                }));
        }
    }));
    CHECK(storesData[0] && !storesData[1]);
    constexpr IntVec2 Offset(-1, -5);
    for (int32 y = 0; y <= 30; ++y) {
        for (int32 x = 0; x <= 15; ++x) {
            REQUIRE(scene.LayerHeight(scene.layers[0], x, y) ==
                    ResizeOldHeight(x + Offset.x, y + Offset.y, 14, 21));
        }
    }

    CHECK(PartsMerge(scene.GetWorld(), scene.guid));
}

// 옛 지형의 패치는 새 지형의 같은 layer에 붙는다. 자리와 값은 그대로다.
TEST(Terrain_ResizeMovesPatches) {
    ResizeScene scene(2, 3, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    TerrainDiscardChangeSink discard;
    REQUIRE(CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainPatchLayer>(), Name{},
                                   settings, discard));
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto patch = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
    REQUIRE(patch);
    const Vec3d location(150.0, 250.0, 40.0);
    CHECK(world.With<TerrainCircleHeightPatch>(patch.Value(),
                                               [&](TerrainCircleHeightPatch& value) noexcept {
                                                   CHECK(value.SetRelativeLocation(location));
                                                   CHECK(value.SetPriority(1234.0));
                                               }));
    REQUIRE(TerrainPatchBinding::Bind(world, patch.Value(), settings, discard));
    REQUIRE(scene.Resize(ResizeTo(15, 1, TerrainResizeMode::Expand)));
    REQUIRE(scene.layers.Size() == 2);
    auto problem = TerrainPatchBinding::Check(world, patch.Value());
    CHECK(problem && problem.Value() == TerrainPatchProblem::None);
    CHECK(world.With<TerrainCircleHeightPatch>(
        patch.Value(), [&](TerrainCircleHeightPatch& value) noexcept {
            CHECK(value.EditLayer() == scene.layers[1]);
            CHECK(value.Priority() == 1234.0);
            CHECK(ResizeNear(value.WorldLocation(), location));
        }));
}

// 줄이면 가운데가 남는다. 새 component 하나보다 작은 쪽은 넓어진다.
TEST(Terrain_ResizeClipKeepsCenter) {
    ResizeScene scene(3, 1, true);
    REQUIRE(scene.ready);
    const Optional<Transform> before = scene.Subsystem().TerrainToWorld(scene.guid);
    REQUIRE(before);
    REQUIRE(scene.Resize(ResizeTo(15, 1, TerrainResizeMode::Clip)));
    // floor((21 − 15) / 2) = 3, floor((7 − 15) / 2) = −4다.
    CHECK(ResizeNear(scene.Origin(), before->TransformPoint(Vec3d(3.0, -4.0, 0.0))));
    CHECK(PartsInfo(scene.GetWorld(), scene.guid)->ComponentCount() == 1);
    for (int32 y = 0; y <= 15; ++y) {
        for (int32 x = 0; x <= 15; ++x) {
            REQUIRE(scene.LayerHeight(scene.layers[0], x, y) ==
                    ResizeOldHeight(x + 3, y - 4, 21, 7));
        }
    }
}

// 다시 샘플하면 칸의 수와 지형의 크기가 그대로고, 높이는 옛 정점 사이의 bilinear 값이다.
TEST(Terrain_ResizeResamples) {
    for (const TerrainResize& resize : {ResizeTo(15, 1, TerrainResizeMode::Resample),
                                        ResizeTo(7, 2, TerrainResizeMode::Resample)}) {
        ResizeScene scene(2, 2, true);
        REQUIRE(scene.ready);
        const Vec3d origin = scene.Origin();
        const Vec3d scale = scene.Scale();
        REQUIRE(scene.Resize(resize));
        const int32 quads = resize.subsectionSizeQuads * resize.numSubsections;
        const double ratio = static_cast<double>(ResizeOldQuads) / quads;
        CHECK(ResizeNear(scene.Origin(), origin));
        CHECK(ResizeNear(scene.Scale(), Vec3d(scale.x * ratio, scale.y * ratio, scale.z)));
        CHECK(PartsInfo(scene.GetWorld(), scene.guid)->ComponentCount() == 4);
        for (int32 y = 0; y <= 2 * quads; ++y) {
            for (int32 x = 0; x <= 2 * quads; ++x) {
                const int64 oldX = static_cast<int64>(x) * ResizeOldQuads;
                const int64 oldY = static_cast<int64>(y) * ResizeOldQuads;
                const int32 left = static_cast<int32>(oldX / quads);
                const int32 above = static_cast<int32>(oldY / quads);
                const int64 restX = oldX % quads;
                const int64 restY = oldY % quads;
                const auto at = [&](int32 stepX, int32 stepY) noexcept {
                    return static_cast<int64>(ResizeOldHeight(left + stepX, above + stepY, 14, 14));
                };
                const int64 sum = at(0, 0) * (quads - restX) * (quads - restY) +
                                  at(1, 0) * restX * (quads - restY) +
                                  at(0, 1) * (quads - restX) * restY + at(1, 1) * restX * restY;
                const int64 total = static_cast<int64>(quads) * quads;
                REQUIRE(scene.LayerHeight(scene.layers[0], x, y) ==
                        static_cast<uint16>((2 * sum + total) / (2 * total)));
            }
        }
    }
}

// 평평한 지형은 다시 샘플해도 한 단계도 움직이지 않는다.
TEST(Terrain_ResizeResampleKeepsFlat) {
    ResizeScene scene(1, 1, false);
    REQUIRE(scene.ready);
    REQUIRE(scene.Resize(ResizeTo(15, 2, TerrainResizeMode::Resample)));
    for (int32 vertex = 0; vertex <= 30; ++vertex) {
        CHECK(scene.LayerHeight(scene.layers[0], vertex, 30 - vertex) ==
              TerrainHeightCodec::DefaultHeight);
    }
}

// 빈 칸은 새 지형에서도 비어 있고, 반만 덮인 새 component의 나머지는 가장 가까운 옛 component를
// 잇는다.
TEST(Terrain_ResizeKeepsGaps) {
    ResizeScene scene(4, 2, true);
    REQUIRE(scene.ready);
    for (const IntVec2& gone : {IntVec2(2, 0), IntVec2(3, 0), IntVec2(3, 1)}) {
        REQUIRE(scene.RemoveComponent(gone));
    }

    REQUIRE(scene.Resize(ResizeTo(7, 2, TerrainResizeMode::Expand)));
    const TerrainInfo* info = PartsInfo(scene.GetWorld(), scene.guid);
    REQUIRE(info != nullptr);
    // 남은 옛 칸의 범위는 3 × 2이라 새 칸은 둘이고, 첫 정점은 옛 (−4, 0)이다.
    CHECK(info->ComponentCount() == 2);
    // 옛 (16, 3)은 빈 칸 (2, 0)이고 가장 가까운 칸은 행 우선으로 앞선 (1, 0)이다.
    CHECK(scene.LayerHeight(scene.layers[0], 20, 3) == PartsHeight(14, 3));
    CHECK(scene.LayerHeight(scene.layers[0], 20, 10) == PartsHeight(16, 10));

    // 다시 샘플하면 같은 칸이 빈다.
    ResizeScene sparse(3, 1, true);
    REQUIRE(sparse.ready && sparse.RemoveComponent(IntVec2(1, 0)));
    REQUIRE(sparse.Resize(ResizeTo(15, 1, TerrainResizeMode::Resample)));
    CHECK(PartsInfo(sparse.GetWorld(), sparse.guid)->ComponentCount() == 2);
    CHECK(PartsComponent(sparse.GetWorld(), sparse.guid, IntVec2(1, 0)).IsNull());
    CHECK(!PartsComponent(sparse.GetWorld(), sparse.guid, IntVec2(2, 0)).IsNull());
}

// 첫 칸이 (0, 0)이 아닌 지형도 자리가 맞는다.
TEST(Terrain_ResizeOffsetCells) {
    for (const TerrainResizeMode mode : {TerrainResizeMode::Expand, TerrainResizeMode::Resample}) {
        ResizeScene scene(3, 1, true);
        REQUIRE(scene.ready && scene.RemoveComponent(IntVec2(0, 0)));
        const Vec3d old =
            scene.Subsystem().TerrainToWorld(scene.guid)->TransformPoint(Vec3d(7.0, 0.0, 0.0));
        REQUIRE(scene.Resize(ResizeTo(7, 2, mode)));
        // Expand면 옛 (7, 0)은 새 (0, 4)고 Resample이면 새 (14, 0)이다.
        const bool resamples = mode == TerrainResizeMode::Resample;
        const Vec3d vertex = resamples ? Vec3d(14.0, 0.0, 0.0) : Vec3d(0.0, 4.0, 0.0);
        CHECK(
            ResizeNear(scene.Subsystem().TerrainToWorld(scene.guid)->TransformPoint(vertex), old));
        CHECK(scene.LayerHeight(scene.layers[0], static_cast<int32>(vertex.x),
                                static_cast<int32>(vertex.y)) == PartsHeight(7, 0));
    }
}

// 칠 layer는 칠한 곳에만 있고, 섞기 alpha는 alpha만 섞는다.
TEST(Terrain_ResizeWeights) {
    ResizeScene scene(2, 1, true, true);
    REQUIRE(scene.ready && scene.PaintRock(scene.base, 3));
    // 첫 칸의 정점 (0, 0)에만 alpha가 있다.
    const ObjectHandle first = PartsComponent(scene.GetWorld(), scene.guid, IntVec2(0, 0));
    const uint16 packed = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagMax);
    REQUIRE(scene.GetWorld().With<TerrainComponent>(first, [&](TerrainComponent& value) noexcept {
        TerrainEditLayerData* layer = value.EditData()->FindLayer(scene.base);
        REQUIRE(layer != nullptr);
        REQUIRE(layer->heightAlpha.TryResize(PartsVerts * PartsVerts));
        layer->heightAlpha[0] = packed;
        TerrainEditLayerWeights* rock = layer->FindWeights(OpsRock);
        REQUIRE(rock != nullptr && rock->alpha.TryResize(PartsVerts * PartsVerts));
        for (uint16& alpha : rock->alpha) {
            alpha = packed;
        }
    }));
    REQUIRE(scene.Resize(ResizeTo(7, 2, TerrainResizeMode::Resample)));
    CHECK(scene.LayerWeight(scene.layers[0], OpsRock, 0, 0) == 255);
    CHECK(scene.LayerWeight(scene.layers[0], OpsRock, 6, 6) == 255);
    // 옛 정점 3과 4의 가운데다.
    CHECK(scene.LayerWeight(scene.layers[0], OpsRock, 7, 0) == 128);
    CHECK(scene.LayerWeight(scene.layers[0], OpsRock, 8, 0) == 0);
    const ObjectHandle left = PartsComponent(scene.GetWorld(), scene.guid, IntVec2(0, 0));
    REQUIRE(scene.GetWorld().With<TerrainComponent>(left, [&](TerrainComponent& value) noexcept {
        const TerrainEditLayerData* layer = value.EditData()->FindLayer(scene.layers[0]);
        REQUIRE(layer != nullptr && layer->heightAlpha.Size() == layer->heights.Size());
        CHECK(layer->heightAlpha[0] == packed);
        CHECK(TerrainAlphaCodec::UnpackFlags(layer->heightAlpha[1]) == TerrainAlphaCodec::FlagMax);
        CHECK(math::Abs(TerrainAlphaCodec::UnpackAlpha(layer->heightAlpha[1]) - 0.5f) < 1.0e-3f);
        CHECK(layer->heightAlpha[2] == 0);
        const TerrainEditLayerWeights* rock = layer->FindWeights(OpsRock);
        REQUIRE(rock != nullptr && rock->alpha.Size() == rock->weights.Size());
        CHECK(rock->alpha[5] == packed);
    }));
    const ObjectHandle right = PartsComponent(scene.GetWorld(), scene.guid, IntVec2(1, 0));
    REQUIRE(scene.GetWorld().With<TerrainComponent>(right, [&](TerrainComponent& value) noexcept {
        const TerrainEditLayerData* layer = value.EditData()->FindLayer(scene.layers[0]);
        REQUIRE(layer != nullptr);
        CHECK(layer->weights.IsEmpty() && layer->heightAlpha.IsEmpty());
    }));
}

// 공유 속성, 표시 이름, edit layer의 종류와 속성이 따라온다. 잠기고 숨은 layer도 옮긴다.
TEST(Terrain_ResizeCopiesProperties) {
    ResizeScene scene(2, 2, true, true);
    REQUIRE(scene.ready);
    const Guid upper = scene.AddLayer(-0.5f);
    REQUIRE(upper != Guid{});
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    TerrainDiscardChangeSink discard;
    REQUIRE(CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainSplineLayer>(),
                                   scene.fixture.Intern("Roads"), settings, discard));
    REQUIRE(SetTerrainEditLayerSubtractive(world, scene.owner, upper, OpsRock, true));
    REQUIRE(SetTerrainEditLayerVisible(world, scene.owner, upper, false));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, upper, true));
    SoftObjectRef<Object> hlodLayer(TerrainAllocator());
    REQUIRE(hlodLayer.TryAssign(AssetId{Guid{0x4c41, 1}}, ""));
    REQUIRE(world.With<Terrain>(scene.owner, [&](Terrain& owner) noexcept -> Result<void> {
        owner.castShadow = false;
        owner.lod0ScreenSize = 0.75f;
        owner.maxPaintedLayersPerComponent = 3;
        if (auto assigned = owner.terrainMaterial.TryAssign(ResizeMaterial, StringView());
            !assigned) {
            return assigned;
        }

        if (auto set = owner.SetIncludeInHlod(false); !set) {
            return set;
        }

        if (auto set = owner.SetHlodLayer(hlodLayer); !set) {
            return set;
        }

        return owner.SetLabel("Highlands");
    }));
    const ObjectHandle old = scene.owner;
    REQUIRE(scene.Resize(ResizeTo(15, 1, TerrainResizeMode::Expand)));
    CHECK(!(scene.owner == old) && scene.layers.Size() == 3);
    ObjectHandle layers[3] = {};
    REQUIRE(world.With<Terrain>(scene.owner, [&](Terrain& owner) noexcept {
        CHECK(!owner.castShadow && owner.lod0ScreenSize == 0.75f);
        CHECK(owner.maxPaintedLayersPerComponent == 3);
        CHECK(owner.terrainMaterial.asset == ResizeMaterial);
        CHECK(owner.Label() == StringView("Highlands"));
        CHECK(!owner.IncludesInHlod() && owner.HlodLayer() == hlodLayer);
        CHECK(owner.targetLayers.Count() == 2);
        CHECK(owner.componentSizeQuads == 15 && owner.subsectionSizeQuads == 15);
        CHECK(owner.numSubsections == 1 && owner.sectionBase == IntVec2());
        REQUIRE(owner.editLayers.Size() == 3);
        for (usize index = 0; index < 3; ++index) {
            layers[index] = owner.editLayers[index];
        }
    }));
    REQUIRE(world.With<TerrainEditLayer>(layers[1], [&](TerrainEditLayer& layer) noexcept {
        CHECK(!layer.visible && layer.locked && layer.heightAlpha == -0.5f);
        REQUIRE(layer.subtractiveLayers.Size() == 1);
        CHECK(layer.subtractiveLayers[0].asset == OpsRock);
        CHECK(layer.guid != upper && layer.guid != Guid{});
    }));
    REQUIRE(world.With<TerrainEditLayer>(layers[2], [&](TerrainEditLayer& layer) noexcept {
        CHECK(layer.name == scene.fixture.Intern("Roads"));
        CHECK(layer.HeightBlendMode() == TerrainHeightBlendMode::LegacyAlphaBlend);
    }));
    CHECK(scene.MergeWeights());
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(Terrain_ResizeRefusals) {
    ResizeScene scene(2, 2, true);
    REQUIRE(scene.ready);
    const auto refuses = [&](const TerrainResize& resize, TerrainResizeRefusal refusal) noexcept {
        const uint32 warnings = scene.logs.ToolWarnings();
        const Guid before = scene.guid;
        TerrainDiscardChangeSink discard;
        const auto resized = ResizeTerrain(scene.GetWorld(), scene.guid, resize, discard);
        return scene.Refusal(resize) == refusal && !resized &&
               resized.Error() == ErrorCode::InvalidArgument &&
               scene.logs.ToolWarnings() == warnings + 1 && scene.Subsystem().InfoCount() == 1 &&
               scene.Subsystem().FindInfo(before) != nullptr;
    };
    CHECK(refuses(ResizeTo(7, 1, TerrainResizeMode::Resample), TerrainResizeRefusal::SameSize));
    CHECK(refuses(ResizeTo(8, 1, TerrainResizeMode::Expand), TerrainResizeRefusal::InvalidSize));
    CHECK(refuses(ResizeTo(7, 3, TerrainResizeMode::Expand), TerrainResizeRefusal::InvalidSize));
    CHECK(refuses(ResizeTo(7, 0, TerrainResizeMode::Expand), TerrainResizeRefusal::InvalidSize));
    TerrainDiscardChangeSink discard;
    const auto missing = ResizeTerrain(scene.GetWorld(), Guid{1, 1},
                                       ResizeTo(15, 1, TerrainResizeMode::Expand), discard);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);

    // 510 quad component는 한 변에 16개까지다.
    ResizeScene wide(17, 1, false);
    REQUIRE(wide.ready);
    CHECK(wide.Refusal(ResizeTo(255, 2, TerrainResizeMode::Resample)) ==
          TerrainResizeRefusal::TooLarge);
    CHECK(wide.Refusal(ResizeTo(255, 2, TerrainResizeMode::Expand)) == TerrainResizeRefusal::None);
}

// 가운데가 빈 지형을 가운데만 남기면 남는 것이 없다.
TEST(Terrain_ResizeNothingLeft) {
    ResizeScene ring(8, 1, true);
    REQUIRE(ring.ready);
    for (int32 x = 1; x < 7; ++x) {
        REQUIRE(ring.RemoveComponent(IntVec2(x, 0)));
    }

    // 56 quad에서 31 quad 하나면 옛 12–43이고 남은 칸은 0–7과 49–56이다.
    CHECK(ring.Refusal(ResizeTo(31, 1, TerrainResizeMode::Clip)) ==
          TerrainResizeRefusal::NothingLeft);
    TerrainDiscardChangeSink discard;
    CHECK(!ResizeTerrain(ring.GetWorld(), ring.guid, ResizeTo(31, 1, TerrainResizeMode::Clip),
                         discard));
    CHECK(PartsInfo(ring.GetWorld(), ring.guid)->ComponentCount() == 2);
}

// 옛 지형을 지우지 못하면 새 지형을 남기지 않는다.
TEST(Terrain_ResizeFailsWhole) {
    class KeepingSink final : public TerrainChangeSink {
    public:
        explicit KeepingSink(ObjectHandle kept) noexcept : kept_(kept) {
        }

        Result<void> RecordChange(const TerrainChangeRecord&) noexcept override {
            return Result<void>::Success();
        }

        Result<void> RecordLayerEntry(const TerrainLayerEntryRecord&) noexcept override {
            return Result<void>::Success();
        }

        Result<void> DestroyActors(World& world,
                                   Span<const ObjectHandle> actors) noexcept override {
            for (const ObjectHandle actor : actors) {
                if (actor == kept_) {
                    return Result<void>::Failure(ErrorCode::Busy);
                }
            }

            return TerrainChangeSink::DestroyActors(world, actors);
        }

    private:
        ObjectHandle kept_{};
    };

    ResizeScene scene(2, 2, true);
    REQUIRE(scene.ready);
    TerrainSettings settings(TerrainAllocator());
    TerrainDiscardChangeSink discard;
    World& world = scene.GetWorld();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto patch = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
    REQUIRE(patch);
    REQUIRE(TerrainPatchBinding::Bind(world, patch.Value(), settings, discard));
    KeepingSink sink(scene.owner);
    ReplacementNotes notes(scene);
    const auto resized = ResizeTerrain(scene.GetWorld(), scene.guid,
                                       ResizeTo(15, 1, TerrainResizeMode::Expand), sink);
    CHECK(!resized && resized.Error() == ErrorCode::Busy);
    CHECK(notes.calls == 0);
    REQUIRE(scene.GetWorld().Settle());
    CHECK(scene.Subsystem().InfoCount() == 1);
    CHECK(PartsInfo(scene.GetWorld(), scene.guid)->ComponentCount() == 4);
    CHECK(scene.logs.ToolErrors() == 1);
    // 옮겼던 패치도 돌아온다.
    auto problem = TerrainPatchBinding::Check(world, patch.Value());
    CHECK(problem && problem.Value() == TerrainPatchProblem::None);
    const TerrainInfo* const info = PartsInfo(world, scene.guid);
    REQUIRE(info != nullptr);
    auto patches = TerrainPatchSet::Collect(world, *info);
    CHECK(patches && patches.Value().PatchCount() == 1);
}

} // namespace rocks::test::terrain_sculpt_world::resize_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
