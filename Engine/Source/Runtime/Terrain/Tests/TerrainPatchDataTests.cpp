// 텍스처 패치의 내부 데이터 시험이다(Docs/Design/Terrain 15.9절 — 에디터 데이터 빌드): 만들기와 id,
// byte 형식의 왕복과 손상, 저장 용도마다 싣는 것, 편집으로 고르는 소스, 새 데이터의 해상도.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/NativeEditData.h>
#include <Object/PropertyPath.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <Terrain/Patches/TerrainPatchDataSet.h>
#include <Terrain/Patches/TerrainPatchImage.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_patch_data_tests_file {

namespace {

using DataRef = SharedPtr<const TerrainPatchData>;

constexpr AssetId DataTexture = AssetId{Guid{0x7061746368646174ull, 1}};
constexpr IntVec2 DataSize{2, 3};
constexpr uint16 DataHeights[] = {0, 32768, 65535, 1, 2, 3};
constexpr uint8 DataWeights[] = {0, 51, 255, 1, 2, 3};

template <typename T>
Array<T> DataCopy(Span<const T> values) noexcept {
    Array<T> made(TerrainAllocator());
    CHECK(made.TryAppend(values));
    return made;
}

DataRef DataOfHeights(bool withAlpha = false) noexcept {
    auto made = TerrainPatchData::MakeHeights(DataSize, DataCopy(Span<const uint16>(DataHeights)),
                                              withAlpha ? DataCopy(Span<const uint8>(DataWeights))
                                                        : Array<uint8>(TerrainAllocator()));
    CHECK(made);
    return made ? made.Value() : DataRef();
}

DataRef DataOfWeights() noexcept {
    auto made = TerrainPatchData::MakeWeights(DataSize, DataCopy(Span<const uint8>(DataWeights)));
    CHECK(made);
    return made ? made.Value() : DataRef();
}

// 텍스처 하나를 준다: 2 × 1이고 Red는 1과 3, Alpha는 0과 1이다.
class DataImages final : public TerrainPatchImageSource {
public:
    Result<Description> Describe(const AssetId& texture) noexcept override {
        if (texture != DataTexture) {
            return Result<Description>::Failure(ErrorCode::NotFound);
        }

        Description described;
        described.state.bytes[0] = 1;
        described.size = IntVec2(2, 1);
        return Result<Description>::Success(described);
    }

    Result<SharedPtr<const TerrainPatchImage>>
    Find(const AssetId& texture, TerrainPatchImageChannel channel) noexcept override {
        using Found = Result<SharedPtr<const TerrainPatchImage>>;
        if (texture != DataTexture) {
            return Found::Failure(ErrorCode::NotFound);
        }

        const bool isAlpha = channel == TerrainPatchImageChannel::Alpha;
        const float values[] = {isAlpha ? 0.0f : 1.0f, isAlpha ? 1.0f : 3.0f};
        TerrainPatchImage image;
        image.size = IntVec2(2, 1);
        CHECK(image.values.TryAppend(Span<const float>(values)));
        auto made = SharedPtr<TerrainPatchImage>::TryMake(TerrainAllocator(), Move(image));
        CHECK(made);
        return made ? Found::Success(made.Value()) : Found::Failure(made.Error());
    }

    uint64 Serial() const noexcept override {
        return 1;
    }
};

// 지형에 붙지 않은 텍스처 패치 하나를 놓은 World다.
struct DataScene {
    DataScene() noexcept {
        if (!fixture.Ready()) {
            return;
        }

        auto actor = fixture.world->SpawnActor<Actor>();
        auto added = actor ? fixture.world->AddComponent<TerrainTexturePatch>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        ready = added.IsOk();
        patch = ready ? added.Value() : ObjectHandle{};
        if (ready) {
            fixture.Subsystem()->SetPatchImages(&images);
        }
    }

    ~DataScene() {
        if (ready) {
            fixture.Subsystem()->SetPatchImages(nullptr);
        }
    }

    template <class Use>
    void With(Use&& use) noexcept {
        CHECK(fixture.world->With<TerrainTexturePatch>(patch, use));
    }

    // 사람이 고른 것처럼 enum 필드를 쓴다.
    template <class E>
    void Choose(const char* name, E chosen) noexcept {
        World& world = *fixture.world;
        SystemAllocator allocator;
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<E>::Id();
        value.signedInteger = static_cast<int64>(chosen);
        auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainTexturePatch>());
        PropertyPathBuffer path;
        REQUIRE(type && ParsePropertyPath(type.Value(), StringView(name), path));
        const ObjectHandle targets[] = {patch};
        CHECK(EditField(world.Objects(), world.Access(), targets, path.View(), value,
                        EditChangeKind::Committed, EditOrigin::User));
    }

    SoftObjectRef<Texture2D> Texture(const AssetId& id) noexcept {
        SoftObjectRef<Texture2D> made(TerrainAllocator());
        CHECK(made.TryAssign(id, StringView()));
        return made;
    }

    DataImages images;
    TerrainTestWorld fixture;
    ObjectHandle patch{};
    bool ready = false;
};

} // namespace

// id는 내용에서 나온다. 크기와 개수가 맞지 않으면 만들지 않는다. 풀면 병합이 읽는 값이다.
TEST(Terrain_PatchDataContents) {
    const DataRef heights = DataOfHeights();
    const DataRef same = DataOfHeights();
    const DataRef withAlpha = DataOfHeights(true);
    const DataRef weights = DataOfWeights();
    REQUIRE(heights && same && withAlpha && weights);
    CHECK(heights->Id() == same->Id() && heights->State() == same->State());
    CHECK(heights->Id() != withAlpha->Id() && heights->Id() != weights->Id());
    CHECK(heights->HoldsHeights() && !heights->HoldsAlpha() && !weights->HoldsHeights());
    CHECK(withAlpha->HoldsAlpha() && heights->Id() != Guid{});

    const auto image = heights->MakeImage();
    REQUIRE(image && image.Value()->values.Size() == 6);
    CHECK(image.Value()->size == DataSize);
    CHECK(image.Value()->values[1] == 32768.0f && image.Value()->values[2] == 65535.0f);
    const auto weightImage = weights->MakeImage();
    REQUIRE(weightImage && weightImage.Value()->values.Size() == 6);
    CHECK(weightImage.Value()->values[1] == 0.2f && weightImage.Value()->values[2] == 1.0f);
    const auto alphaImage = withAlpha->MakeAlphaImage();
    REQUIRE(alphaImage && alphaImage.Value()->values.Size() == 6);
    CHECK(alphaImage.Value()->values[2] == 1.0f);
    CHECK(heights->MakeAlphaImage().Error() == ErrorCode::NotFound);

    CHECK(!TerrainPatchData::MakeHeights(IntVec2(2, 2), DataCopy(Span<const uint16>(DataHeights))));
    CHECK(!TerrainPatchData::MakeHeights(IntVec2(0, 3), Array<uint16>(TerrainAllocator())));
    CHECK(!TerrainPatchData::MakeWeights(IntVec2(TerrainPatchData::MaxSize + 1, 1),
                                         DataCopy(Span<const uint8>(DataWeights))));
    CHECK(!TerrainPatchData::MakeHeights(DataSize, DataCopy(Span<const uint16>(DataHeights)),
                                         DataCopy(Span<const uint8>(DataWeights, 2))));
}

// 쓰는 것만 적고, 읽으면 같은 데이터다. 같은 데이터를 두 번 넣어도 하나다.
TEST(Terrain_PatchDataSetRoundTrip) {
    TerrainPatchDataSet set;
    const auto heights = set.Add(DataOfHeights(true));
    const auto weights = set.Add(DataOfWeights());
    REQUIRE(heights && weights && set.Add(DataOfWeights()));
    CHECK(set.Count() == 2);
    CHECK(!set.Add(DataRef()));
    CHECK(!set.Find(Guid{1, 2}));

    Array<uint8> all(TerrainAllocator());
    Array<uint8> one(TerrainAllocator());
    Array<uint8> none(TerrainAllocator());
    const Guid used[] = {weights.Value(), Guid{1, 2}, weights.Value()};
    const Guid unknown[] = {Guid{1, 2}};
    REQUIRE(set.WriteAll(all) && set.Write(used, one) && set.Write(unknown, none));
    CHECK(none.IsEmpty() && one.Size() < all.Size());

    const auto both = TerrainPatchDataSet::Read(all.View());
    REQUIRE(both && both.Value().Count() == 2);
    const DataRef read = both.Value().Find(heights.Value());
    REQUIRE(read && read->Heights().Size() == 6 && read->Alpha().Size() == 6);
    CHECK(read->Size() == DataSize && read->Heights()[2] == 65535 && read->Alpha()[1] == 51);
    const auto single = TerrainPatchDataSet::Read(one.View());
    REQUIRE(single && single.Value().Count() == 1);
    CHECK(single.Value().Find(weights.Value()));
    const auto empty = TerrainPatchDataSet::Read({});
    CHECK(empty && empty.Value().Count() == 0);
}

// 잘리거나 바뀐 byte는 CorruptData, 새 버전은 Unsupported다.
TEST(Terrain_PatchDataSetRefusesDamage) {
    TerrainPatchDataSet set;
    REQUIRE(set.Add(DataOfHeights(true)) && set.Add(DataOfWeights()));
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(set.WriteAll(bytes));
    for (usize size = 1; size < bytes.Size(); ++size) {
        const auto read = TerrainPatchDataSet::Read(bytes.View().Left(size));
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }

    constexpr usize VersionAt = 4;
    for (usize at = 0; at < bytes.Size(); ++at) {
        if (at == VersionAt || at == VersionAt + 1) {
            continue;
        }

        bytes[at] ^= 0x01;
        CHECK(!TerrainPatchDataSet::Read(bytes.View()));
        bytes[at] ^= 0x01;
    }

    REQUIRE(bytes.TryPushBack(0));
    CHECK(TerrainPatchDataSet::Read(bytes.View()).Error() == ErrorCode::CorruptData);
    (void)bytes.TryPopBack();
    bytes[VersionAt] = TerrainPatchDataSet::Version + 1;
    CHECK(TerrainPatchDataSet::Read(bytes.View()).Error() == ErrorCode::Unsupported);
    bytes[VersionAt] = 0;
    CHECK(TerrainPatchDataSet::Read(bytes.View()).Error() == ErrorCode::CorruptData);
}

// 레벨 저장과 복제는 필드가 가리키는 것만 싣고 undo는 모두 싣는다. 읽지 못하면 데이터가 없다.
TEST(Terrain_PatchDataNativeEditData) {
    DataScene scene;
    REQUIRE(scene.ready);
    Guid kept;
    Guid unused;
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        const auto first = patch.AddData(DataOfHeights());
        const auto second = patch.AddData(DataOfHeights(true));
        REQUIRE(first && second);
        CHECK(patch.SetHeightData(second.Value()) && patch.SetHeightData(first.Value()));
        kept = first.Value();
        unused = second.Value();
        CHECK(patch.HeightSource() == TerrainPatchSourceKind::Internal);
        CHECK(!patch.SetHeightData(Guid{1, 2}));
    });
    for (const NativeEditDataPurpose purpose :
         {NativeEditDataPurpose::Undo, NativeEditDataPurpose::Tryout,
          NativeEditDataPurpose::Duplicate, NativeEditDataPurpose::LevelSave}) {
        Array<uint8> bytes(TerrainAllocator());
        scene.With([&](TerrainTexturePatch& patch) noexcept {
            NativeEditDataWriter writer(bytes, purpose);
            CHECK(patch.WriteNativeEditData(writer));
            NativeEditDataReader reader(bytes.View(), purpose);
            CHECK(patch.ReadNativeEditData(reader));
            CHECK(patch.FindData(kept));
            CHECK(static_cast<bool>(patch.FindData(unused)) ==
                  (purpose == NativeEditDataPurpose::Undo));
        });
    }

    scene.With([&](TerrainTexturePatch& patch) noexcept {
        const uint8 broken[] = {1, 2, 3};
        NativeEditDataReader reader{Span<const uint8>(broken)};
        CHECK(!patch.ReadNativeEditData(reader));
        CHECK(!patch.FindData(kept) && patch.HeightData() == kept);
    });
}

// 소스를 Internal로 고르면 에셋의 내용이 heightmap 값으로 담기고 참조가 빈다. 에셋이 없으면
// 평평하다. 다른 소스로 바꾸면 데이터를 놓는다.
TEST(Terrain_PatchDataSourceChoice) {
    DataScene scene;
    REQUIRE(scene.ready);
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetHeightTexture(scene.Texture(DataTexture)));
        CHECK(patch.SetHeightSource(TerrainPatchSourceKind::TextureAsset));
        TerrainPatchAlphaSettings alpha(TerrainAllocator());
        alpha.source = TerrainPatchAlphaSourceKind::SourceTextureChannel;
        CHECK(patch.SetHeightAlpha(alpha));
    });
    scene.Choose("heightSource", TerrainPatchSourceKind::Internal);
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.HeightSource() == TerrainPatchSourceKind::Internal);
        CHECK(patch.HeightTexture().asset.IsNull());
        const DataRef data = patch.FindData(patch.HeightData());
        REQUIRE(data && data->Heights().Size() == 2 && data->Alpha().Size() == 2);
        // 1 cm와 3 cm다. 붙은 지형이 없으면 지형의 scale은 1이다.
        CHECK(data->Heights()[0] == TerrainHeightCodec::DefaultHeight + 128);
        CHECK(data->Heights()[1] == TerrainHeightCodec::DefaultHeight + 384);
        CHECK(data->Alpha()[0] == 0 && data->Alpha()[1] == 255);
    });

    scene.Choose("heightSource", TerrainPatchSourceKind::None);
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.HeightData() == Guid{});
        CHECK(patch.SetBasesResolutionOffTerrain(false) && patch.SetInitSize(IntVec2(5, 7)));
    });
    scene.Choose("heightSource", TerrainPatchSourceKind::Internal);
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        const DataRef data = patch.FindData(patch.HeightData());
        REQUIRE(data);
        CHECK(data->Size() == IntVec2(5, 7));
        CHECK(data->Heights()[0] == TerrainHeightCodec::DefaultHeight && !data->HoldsAlpha());
    });

    scene.Choose("weightAlpha.source", TerrainPatchAlphaSourceKind::Internal);
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        const DataRef data = patch.FindData(patch.WeightAlpha().data);
        REQUIRE(data && !data->HoldsHeights());
        CHECK(data->Weights()[0] == 255);
    });
}

// 에셋을 읽지 못하면 소스는 TextureAsset으로 남고 에셋 참조도 그대로다.
TEST(Terrain_PatchDataSourceKeepsUnreadable) {
    DataScene scene;
    REQUIRE(scene.ready);
    constexpr AssetId Missing = AssetId{Guid{0x7061746368646174ull, 9}};
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetHeightTexture(scene.Texture(Missing)));
        CHECK(patch.SetHeightSource(TerrainPatchSourceKind::TextureAsset));
        CHECK(patch.SetHeightSource(TerrainPatchSourceKind::Internal).Error() ==
              ErrorCode::NotFound);
    });
    scene.Choose("heightSource", TerrainPatchSourceKind::Internal);
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.HeightSource() == TerrainPatchSourceKind::TextureAsset);
        CHECK(patch.HeightTexture().asset == Missing && patch.HeightData() == Guid{});
    });
}

// 지형에서 정하는 해상도는 칸 수보다 하나 많다. 배율은 칸을 나눈다. 계산 오차는 칸을 늘리지 않는다.
TEST(Terrain_PatchDataInitialResolution) {
    DataScene scene;
    REQUIRE(scene.ready);
    const Transform frame(Quatd::Identity(), Vec3d::Zero(), Vec3d(100.0, 50.0, 100.0));
    scene.With([&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetUnscaledCoverage(Vec2d(1000.0, 1050.0)));
        CHECK(patch.InitialResolution(&frame) == IntVec2(11, 12));
        CHECK(patch.SetUnscaledCoverage(Vec2d(1000.000001, 999.999999)));
        CHECK(patch.InitialResolution(&frame) == IntVec2(11, 11));
        CHECK(patch.SetResolutionMultiplier(2.0f));
        CHECK(patch.InitialResolution(&frame) == IntVec2(21, 21));
        CHECK(patch.SetResolutionMultiplier(0.0f));
        CHECK(patch.InitialResolution(&frame) == IntVec2(11, 11));
        CHECK(patch.SetInitSize(IntVec2(9, 4)));
        CHECK(patch.InitialResolution(nullptr) == IntVec2(9, 4));
        CHECK(patch.SetBasesResolutionOffTerrain(false));
        CHECK(patch.InitialResolution(&frame) == IntVec2(9, 4));
    });
}

} // namespace rocks::test::terrain_patch_data_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
