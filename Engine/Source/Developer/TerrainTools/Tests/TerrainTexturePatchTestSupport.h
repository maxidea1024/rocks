#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainPatchTestSupport.h"

// 텍스처 패치 시험의 텍스처 값 소스와 놓기 도우미다(Docs/Design/Terrain 15.5절).
namespace rocks::test::terrain_edit_layer_ops {

inline constexpr AssetId PatchHeightMap = AssetId{Guid{0x7061746368696d67ull, 1}};
inline constexpr AssetId PatchAlphaMap = AssetId{Guid{0x7061746368696d67ull, 2}};
// 시험 패치의 폭이다(정점).
inline constexpr double PatchImageSpan = 20.0;

// 메모리에 있는 텍스처를 준다. 값은 channel마다 따로 둔다.
class PatchTestImages final : public TerrainPatchImageSource {
public:
    // texture의 channel 값을 놓거나 바꾼다. values는 size.x × size.y개다.
    void Set(const AssetId& texture, TerrainPatchImageChannel channel, IntVec2 size,
             Span<const float> values) noexcept {
        TerrainPatchImage image;
        image.size = size;
        REQUIRE(image.values.TryAppend(values));
        auto made = SharedPtr<TerrainPatchImage>::TryMake(TerrainAllocator(), Move(image));
        REQUIRE(made);
        ++serial;
        for (Item& item : items) {
            // 내용이 바뀌면 channel 모두의 해시가 바뀐다.
            item.version = item.texture == texture ? serial : item.version;
            if (item.texture == texture && item.channel == channel) {
                item.image = Move(made.Value());
                return;
            }
        }

        Item item;
        item.texture = texture;
        item.channel = channel;
        item.version = serial;
        item.image = Move(made.Value());
        REQUIRE(items.TryPushBack(Move(item)));
    }

    Result<Description> Describe(const AssetId& texture) noexcept override {
        ++describeCount;
        if (describeError != ErrorCode::None) {
            return Result<Description>::Failure(describeError);
        }

        for (const Item& item : items) {
            if (item.texture == texture) {
                Description described;
                described.state.bytes[0] = static_cast<uint8>(item.version);
                described.state.bytes[1] = static_cast<uint8>(texture.value.low);
                described.size = item.image->size;
                return Result<Description>::Success(described);
            }
        }

        return Result<Description>::Failure(ErrorCode::NotFound);
    }

    Result<SharedPtr<const TerrainPatchImage>>
    Find(const AssetId& texture, TerrainPatchImageChannel channel) noexcept override {
        using Found = Result<SharedPtr<const TerrainPatchImage>>;
        ++findCount;
        if (findError != ErrorCode::None) {
            return Found::Failure(findError);
        }

        for (const Item& item : items) {
            if (item.texture == texture && item.channel == channel) {
                return Found::Success(item.image);
            }
        }

        return Found::Failure(ErrorCode::NotFound);
    }

    uint64 Serial() const noexcept override {
        return serial;
    }

    struct Item {
        AssetId texture;
        TerrainPatchImageChannel channel = TerrainPatchImageChannel::Red;
        uint64 version = 0;
        SharedPtr<const TerrainPatchImage> image;
    };

    Array<Item> items{TerrainAllocator()};
    uint64 serial = 1;
    usize describeCount = 0;
    usize findCount = 0;
    ErrorCode describeError = ErrorCode::None;
    ErrorCode findError = ErrorCode::None;
};

inline SoftObjectRef<Texture2D> PatchTextureRef(const AssetId& texture) noexcept {
    SoftObjectRef<Texture2D> made(TerrainAllocator());
    CHECK(texture.IsNull() || made.TryAssign(texture, StringView()));
    return made;
}

// center(정점)에 폭 PatchImageSpan인 텍스처 패치를 놓고 이 지형의 패치 layer에 붙인다. 패치의
// 높이는 height이고, 나머지 값은 write(TerrainTexturePatch&)가 정한다.
template <class Write>
ObjectHandle AddTexturePatch(PatchPlacer& patches, const Vec2d& center, uint16 height,
                             Write&& write) noexcept {
    World& world = patches.GetWorld();
    auto actor = world.SpawnActor<Actor>();
    auto owner = world.MakeEntityRef(TerrainAllocator(), patches.scene.owner);
    CHECK(actor && owner);
    if (!actor || !owner) {
        return {};
    }

    auto added = world.AddComponent<TerrainTexturePatch>(actor.Value());
    CHECK(added);
    if (!added) {
        return {};
    }

    const Vec3d location = patches.frame.TransformPoint(
        Vec3d(center.x, center.y, TerrainHeightCodec::ToLocalHeight(height)));
    CHECK(world.With<TerrainTexturePatch>(added.Value(), [&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetRelativeLocation(location));
        CHECK(patch.SetUnscaledCoverage(
            Vec2d(PatchImageSpan * patches.frame.scale.x, PatchImageSpan * patches.frame.scale.y)));
        CHECK(patch.SetTerrain(owner.Value()));
        CHECK(patch.SetEditLayer(patches.layer));
        write(patch);
    }));
    return added.Value();
}

// 패치의 높이를 texture의 Red로 정한다.
inline void UsePatchHeights(TerrainTexturePatch& patch,
                            const AssetId& texture = PatchHeightMap) noexcept {
    CHECK(patch.SetHeightSource(TerrainPatchSourceKind::TextureAsset));
    CHECK(patch.SetHeightTexture(PatchTextureRef(texture)));
}

inline constexpr Vec2d TextureCenter{20.0, 20.0};
inline constexpr IntVec2 TextureTwo{2, 2};

// 양자화한 값이 한 칸 안에서 같은지다.
inline bool TextureNearStep(int32 left, int32 right) noexcept {
    return math::Abs(left - right) <= 1;
}

// 텍스처를 쓰는 장면이다. 칠 layer 이름 Grass와 Rock이 있다.
struct TextureScene {
    // ground가 있으면 지형을 그 자리와 크기로 놓는다.
    explicit TextureScene(const Transform* ground = nullptr) noexcept
        : ops(OpsLayerCount, false, true, true, nullptr, Targets), patches(ops),
          ready(Place(ground) && patches.Prepare()) {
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

    bool Place(const Transform* ground) noexcept {
        if (!ops.ready || ground == nullptr) {
            return ops.ready;
        }

        auto root = ops.GetWorld().With<Actor>(
            ops.owner, [](Actor& actor) noexcept { return actor.RootComponent(); });
        return root && ops.GetWorld()
                           .With<SceneComponent>(root.Value(),
                                                 [&](SceneComponent& scene) noexcept {
                                                     return scene.SetRelativeTransform(*ground);
                                                 })
                           .IsOk();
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

} // namespace rocks::test::terrain_edit_layer_ops
#endif // ROCKS_WITH_EDITOR_DATA
