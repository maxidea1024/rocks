// 표면 너겟 캐시 시험이다(Docs/Design/Ignis 14.9.7절 "캐시" — IG4a5d): 채널 읽기·쓰기와 깨진 값,
// 둘째 추출은 평가하지 않음(메모리·디스크), 깨진 값은 다시 평가, 키 항목마다 닿는 표면만 다시 평가,
// clip·two-sided만 바꾸면 적중하고 장면에는 새 값이 담김. 텍스처 항목은
// BakeMaterialTextureExtractTests.cpp가 본다.
#include "ExtractBothWays.h"
#include "../Private/Extract/ExtractSurfaceNuggets.h"
#include "../Private/Surface/BakeSurfaceEvaluate.h"
#include "../Private/Surface/BakeSurfacePlan.h"
#include "IgnisMaterialExtractFixture.h"
#include "IgnisNuggetScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Platform/File.h>

using namespace rocks;
namespace bake_surface_nugget_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;
using namespace rocks::bake_extract;
using namespace rocks::bake_surface;

namespace {

// 섞인 장면의 평가할 표면 수다: 재질 공간 조합 넷(흰·빨강·초록·emissive)과 UV1 조합의 Floor·ISM.
constexpr uint32 MixedSurfaces = 7;
constexpr uint16 StoredHalf = 0x3800;
constexpr uint8 GarbageByte = 0xAB;
constexpr ContentHash TestKey{{1, 2, 3}};
constexpr float NewBoost = 2.0f;
constexpr float NewScale = 0.5f;
constexpr float NewClip = 0.75f;
constexpr int32 NewResolution = 64;
constexpr Vec3d NewBuildScale(1.0, 1.0, 2.0);
constexpr Vec3d MovedIsm(2500.0, 100.0, 0.0);

bool ExtractCached(Fixture& fixture, NuggetScene& nuggets, BakeExtractResult& out) noexcept {
    BakeExtractOptions options = fixture.Options();
    options.nuggets = nuggets.cache.Get();
    const bool extracted = ExtractBothWays(fixture.GetWorld(), options, out, fixture.cache).IsOk();
    PrintDiagnostics(out);
    return extracted && out.status == BakeExtractStatus::Ok;
}

// directory 바로 아래의 이름을 모은다(디렉터리가 아니면 빈다).
struct NameList {
    explicit NameList(Allocator& allocator) noexcept : names(allocator) {
    }

    Array<String> names;
    bool complete = true;
};

NameList NamesIn(Allocator& allocator, StringView directory) noexcept {
    NameList list(allocator);
    (void)platform::PhysicalFileSystem().EnumerateDirectory(
        directory.Data(), directory.ByteCount(),
        [](const platform::DirectoryEntry& entry, void* context) noexcept {
            NameList& out = *static_cast<NameList*>(context);
            String name(out.names.GetAllocator());
            out.complete = out.complete &&
                           name.TryAssign(StringView(entry.name, entry.nameBytes)).IsOk() &&
                           out.names.TryPushBack(Move(name)).IsOk();
            return out.complete;
        },
        &list);
    return list;
}

bool AppendName(String& path, StringView name) noexcept {
    return path.TryAppend("/").IsOk() && path.TryAppend(name).IsOk();
}

// 디스크 캐시의 항목(<루트>/<키 앞 두 글자>/<키>.rnug)을 모두 지우고 그 키를 모은다.
bool TakeStoredKeys(NuggetScene& nuggets, Array<ContentHash>& keys) noexcept {
    Allocator& allocator = nuggets.allocator;
    String root(allocator);
    if (!ResolveNuggetLocalPath(nuggets.settings, nuggets.project.Root(), root)) {
        return false;
    }

    const NameList directories = NamesIn(allocator, root.View());
    for (const String& directory : directories.names) {
        String folder(allocator);
        if (!folder.TryAssign(root.View()) || !AppendName(folder, directory.View())) {
            return false;
        }

        const NameList files = NamesIn(allocator, folder.View());
        for (const String& file : files.names) {
            const StringView name = file.View();
            if (!name.EndsWith(".rnug", StringComparison::CaseSensitive)) {
                continue;
            }

            auto key = ContentHash::ParseHex(StringView(name.Data(), ContentHash::HexBytes));
            String path(allocator);
            if (!key || !keys.TryPushBack(key.Value()) || !path.TryAssign(folder.View()) ||
                !AppendName(path, name) ||
                !platform::PhysicalFileSystem().Delete(path.View().Data(),
                                                       path.View().ByteCount())) {
                return false;
            }
        }

        if (!files.complete) {
            return false;
        }
    }

    return directories.complete;
}

const BakeMaterialSurface* SurfaceOf(const BakeExtractResult& result, AssetId material) noexcept {
    for (usize index = 0; index < result.scene.materialCombos.Size(); ++index) {
        if (result.scene.materialCombos[index].material == material) {
            return &result.scene.materialSurfaces[index];
        }
    }

    return nullptr;
}

} // namespace

// 쓴 채널을 그대로 읽는다. 해석할 수 없는 byte와 계획과 다른 크기는 깨진 값이고, 치운 뒤에는 다시
// 쓸 수 있다.
TEST(BakeSurfaceNugget_ReadWrite) {
    SystemAllocator allocator;
    NuggetScene nuggets(allocator);
    REQUIRE(nuggets.ready);
    BakeSurfacePlan plan;
    plan.channels = BakeChannelsOf(BakeBlendMode::Opaque, false);
    plan.passCount = 1;
    plan.passes[0].channels = plan.channels;
    plan.passes[0].size = 16;
    const SurfaceNuggetShape shape{&plan, BakeSurfaceSampling::Grid, 0};
    BakeSurfaceChannels loaded(allocator);
    auto read = ReadSurfaceNugget(allocator, *nuggets.cache, TestKey, shape, loaded);
    REQUIRE(static_cast<bool>(read));
    CHECK(!read.Value().hit && !read.Value().broken);

    // 해석할 수 없는 값이다.
    NuggetValue garbage(allocator);
    REQUIRE(garbage.bytes.TryPushBack(GarbageByte).IsOk());
    NuggetCachePut put;
    put.bucket = NuggetBucketBakeSurface;
    put.key = TestKey;
    put.values = Span<NuggetValue>(&garbage, 1);
    REQUIRE(nuggets.cache->Put(put).status == NuggetStatus::Stored);
    REQUIRE(nuggets.Reopen());
    read = ReadSurfaceNugget(allocator, *nuggets.cache, TestKey, shape, loaded);
    REQUIRE(static_cast<bool>(read));
    CHECK(!read.Value().hit && read.Value().broken);
    CHECK(!loaded.albedo.IsPresent());
    auto rejected = nuggets.cache->Reject(NuggetBucketBakeSurface, TestKey, read.Value().digest);
    REQUIRE(static_cast<bool>(rejected));
    CHECK(rejected.Value());

    BakeSurfaceChannels channels(allocator);
    REQUIRE(PrepareBakeSurfaceChannels(plan.channels, 16, 16 * 16, channels).IsOk());
    channels.albedo.values[5] = StoredHalf;
    REQUIRE(WriteSurfaceNugget(allocator, *nuggets.cache, TestKey, channels).IsOk());
    REQUIRE(nuggets.Reopen());
    read = ReadSurfaceNugget(allocator, *nuggets.cache, TestKey, shape, loaded);
    REQUIRE(static_cast<bool>(read));
    REQUIRE(read.Value().hit && !read.Value().broken);
    REQUIRE(loaded.albedo.values.Size() == channels.albedo.values.Size());
    CHECK(loaded.albedo.values[5] == StoredHalf && loaded.albedo.values[4] == 0);
    CHECK(loaded.normal.size == 16 && !loaded.opacity.IsPresent());

    // 크기나 있는 채널이 계획과 다르면 깨진 값이다.
    const SurfaceNuggetShape larger{&plan, BakeSurfaceSampling::Grid, 32};
    read = ReadSurfaceNugget(allocator, *nuggets.cache, TestKey, larger, loaded);
    CHECK(read && !read.Value().hit && read.Value().broken);
    BakeSurfacePlan masked = plan;
    masked.channels = BakeChannelsOf(BakeBlendMode::Masked, false);
    masked.passes[0].channels = masked.channels;
    const SurfaceNuggetShape other{&masked, BakeSurfaceSampling::Grid, 0};
    read = ReadSurfaceNugget(allocator, *nuggets.cache, TestKey, other, loaded);
    CHECK(read && !read.Value().hit && read.Value().broken);
}

// 둘째 추출은 모두 적중해 평가 묶음이 0이고 장면 byte가 같다. 캐시를 다시 열어도(디스크) 같다.
// 캐시가 없는 추출과도 같다.
TEST(BakeSurfaceNugget_SecondExtract) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    NuggetScene nuggets(fixture.env.allocator);
    REQUIRE(nuggets.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(fixture, ism));
    BakeExtractResult plain;
    REQUIRE(fixture.Extract(plain).IsOk());
    REQUIRE(plain.status == BakeExtractStatus::Ok);
    CHECK(plain.surfaceStats.surfaces == MixedSurfaces);
    CHECK(plain.surfaceStats.cached == 0);
    CHECK(plain.surfaceStats.batches > 0);

    BakeExtractResult first;
    REQUIRE(ExtractCached(fixture, nuggets, first));
    CHECK(first.surfaceStats.cached == 0);
    CHECK(first.surfaceStats.batches == plain.surfaceStats.batches);
    CHECK(RevisionOf(first) == RevisionOf(plain));

    for (const bool reopen : {false, true}) {
        REQUIRE(!reopen || nuggets.Reopen());
        BakeExtractResult again;
        REQUIRE(ExtractCached(fixture, nuggets, again));
        CHECK(again.surfaceStats.surfaces == MixedSurfaces);
        CHECK(again.surfaceStats.cached == MixedSurfaces);
        CHECK(again.surfaceStats.batches == 0);
        CHECK(RevisionOf(again) == RevisionOf(plain));
    }
}

// 캐시에 해석할 수 없는 값이 있으면 치우고 다시 평가해 넣는다. 결과는 캐시 없는 추출과 같다.
TEST(BakeSurfaceNugget_BrokenValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    NuggetScene nuggets(fixture.env.allocator);
    REQUIRE(nuggets.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(fixture, ism));
    BakeExtractResult first;
    REQUIRE(ExtractCached(fixture, nuggets, first));
    const ContentHash revision = RevisionOf(first);

    // 같은 키에 깨진 값을 넣는다.
    Array<ContentHash> keys(fixture.env.allocator);
    REQUIRE(TakeStoredKeys(nuggets, keys));
    REQUIRE(keys.Size() == MixedSurfaces);
    REQUIRE(nuggets.Reopen());
    for (const ContentHash& key : keys) {
        NuggetValue garbage(fixture.env.allocator);
        REQUIRE(garbage.bytes.TryPushBack(GarbageByte).IsOk());
        NuggetCachePut put;
        put.bucket = NuggetBucketBakeSurface;
        put.key = key;
        put.values = Span<NuggetValue>(&garbage, 1);
        REQUIRE(nuggets.cache->Put(put).status == NuggetStatus::Stored);
    }

    for (const uint32 cached : {0u, MixedSurfaces}) {
        REQUIRE(nuggets.Reopen());
        BakeExtractResult again;
        REQUIRE(ExtractCached(fixture, nuggets, again));
        CHECK(again.surfaceStats.cached == cached);
        CHECK(RevisionOf(again) == revision);
    }
}

// 코드를 옮기거나 나눠도 키와 추출한 장면은 적어 둔 값 그대로다(14.9.12절). 키가 바뀌면 이미 구운
// 레벨이 모두 낡은 것이 된다. 평가 결과나 표기를 일부러 바꿨을 때만 판 번호와 함께 새 값을 적는다.
TEST(BakeSurfaceNugget_MatchesRecordedKeys) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    NuggetScene nuggets(fixture.env.allocator);
    REQUIRE(nuggets.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult box;
    REQUIRE(fixture.Extract(box).IsOk());
    const ContentHash revision = RevisionOf(box);

    Fixture mixed;
    REQUIRE(mixed.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(mixed, ism));
    BakeExtractResult result;
    REQUIRE(ExtractCached(mixed, nuggets, result));
    Array<ContentHash> keys(mixed.env.allocator);
    REQUIRE(TakeStoredKeys(nuggets, keys));
    REQUIRE(keys.Size() == MixedSurfaces);
    // 디렉터리를 읽는 순서에 기대지 않게 XOR로 묶는다.
    ContentHash combined;
    for (const ContentHash& key : keys) {
        for (usize index = 0; index < sizeof(key.bytes); ++index) {
            combined.bytes[index] = static_cast<uint8>(combined.bytes[index] ^ key.bytes[index]);
        }
    }

#if ROCKS_ARCH_X64
    // 빈 값이면 지금 값을 찍고 실패한다.
    constexpr StringView RecordedRevision =
        "fca1907df09724452575531aea38c28b24bc66bc848883e6a332058616151712";
    constexpr StringView RecordedKeys =
        "cf0aaf674b0115fde5e326aad32f30ff70dfdb6a2ea07fa5e9975ab08c146894";
    const auto matches = [](const char* what, const ContentHash& value,
                            StringView recorded) noexcept {
        char hash[ContentHash::HexBytes + 1];
        value.ToHex(hash);
        if (StringView(hash) == recorded) {
            return true;
        }

        printf("  %s %s\n", what, hash);
        return false;
    };
    CHECK(matches("revision", revision, RecordedRevision));
    CHECK(matches("keys", combined, RecordedKeys));
#endif
}

// 바꾼 입력이 닿는 표면만 다시 평가하고, 결과는 캐시 없는 추출과 같다. clip과 two-sided는 채널에
// 닿지 않아 모두 적중하고 장면에는 새 값이 담긴다.
TEST(BakeSurfaceNugget_KeyInputs) {
    enum class Input : uint8 {
        EmissiveBoost,
        DiffuseBoost,
        ExportScale,
        CastShadowAsMasked,
        Clip,
        TwoSided,
        Instance,
        Resolution,
        LightmapChannel,
        MeshShape,
    };
    // 앞 변경 위에 이어서 바꾼다.
    const struct {
        Input input;
        uint32 evaluated;
    } cases[] = {
        {Input::EmissiveBoost, 0},      {Input::DiffuseBoost, 0}, {Input::ExportScale, 1},
        {Input::CastShadowAsMasked, 1}, {Input::Clip, 0},         {Input::TwoSided, 0},
        {Input::Instance, 1},           {Input::Resolution, 1},   {Input::LightmapChannel, 2},
        {Input::MeshShape, 2}};
    Fixture fixture;
    REQUIRE(fixture.ready);
    NuggetScene nuggets(fixture.env.allocator);
    REQUIRE(nuggets.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(fixture, ism));
    BakeExtractResult first;
    REQUIRE(ExtractCached(fixture, nuggets, first));
    const AssetId glow = TestMaterialId(GlowMaterial);
    for (const auto& item : cases) {
        const auto edit = [&](Material& material) noexcept {
            switch (item.input) {
            case Input::EmissiveBoost:
                material.lightBakeSettings.emissiveBoost = NewBoost;
                break;
            case Input::DiffuseBoost:
                material.lightBakeSettings.diffuseBoost = NewBoost;
                break;
            case Input::ExportScale:
                material.lightBakeSettings.exportResolutionScale = NewScale;
                break;
            case Input::CastShadowAsMasked:
                material.lightBakeSettings.castShadowAsMasked = true;
                break;
            case Input::Clip:
                material.traits.opacityMaskClipValue = NewClip;
                break;
            default:
                material.traits.twoSided = true;
                break;
            }
        };
        switch (item.input) {
        case Input::Instance:
            // ISM을 옮기면 장면 원점도 바뀌지만 Floor의 값은 world 기준이라 그대로다.
            REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
                ism, [](InstancedStaticMeshComponent& component) noexcept {
                    return component.SetRelativeLocation(MovedIsm);
                }));
            break;
        case Input::Resolution:
            REQUIRE(fixture.OverrideResolution(CornellPart::Floor, NewResolution));
            break;
        case Input::LightmapChannel:
            REQUIRE(EditAsset<StaticMesh>(fixture, fixture.mesh, [](StaticMesh& mesh) noexcept {
                mesh.lightMapCoordinateIndex = 0;
            }));
            break;
        case Input::MeshShape:
            // 정점 위치만 바뀐다. 이 메시를 인스턴스 공간으로 읽는 표면은 Floor와 ISM이다.
            REQUIRE(EditAsset<StaticMesh>(fixture, fixture.mesh, [](StaticMesh& mesh) noexcept {
                mesh.sourceLods[0].build.buildScale = NewBuildScale;
            }));
            break;
        default:
            REQUIRE(EditAsset<Material>(fixture, glow, edit));
            break;
        }

        BakeExtractResult cached;
        REQUIRE(ExtractCached(fixture, nuggets, cached));
        BakeExtractResult plain;
        REQUIRE(fixture.Extract(plain).IsOk());
        const uint32 evaluated = cached.surfaceStats.surfaces - cached.surfaceStats.cached;
        if (evaluated != item.evaluated) {
            printf("  input %u: %u evaluated, expected %u\n", static_cast<unsigned>(item.input),
                   evaluated, item.evaluated);
        }

        CHECK(evaluated == item.evaluated);
        CHECK(RevisionOf(cached) == RevisionOf(plain));
        const BakeMaterialSurface* surface = SurfaceOf(cached, glow);
        REQUIRE(surface != nullptr);
        CHECK((surface->opacityClip == NewClip) == (item.input >= Input::Clip));
        CHECK(surface->twoSided == (item.input >= Input::TwoSided));
    }
}

// 머티리얼이 읽는 custom primitive data만 키에 든다: 읽는 번호를 바꾼 물체 하나만 다시 평가한다.
TEST(BakeSurfaceNugget_CustomPrimitiveData) {
    constexpr uint64 MaterialNumber = 62;
    constexpr uint8 DataIndex = 3;
    const struct {
        CornellPart part;
        usize index;
        uint32 evaluated;
    } cases[] = {{CornellPart::Floor, DataIndex, 1},
                 {CornellPart::Floor, DataIndex + 1, 0},
                 {CornellPart::Floor, DataIndex - 1, 0},
                 {CornellPart::Ceiling, DataIndex, 0}};
    Fixture fixture;
    REQUIRE(fixture.ready && fixture.Build());
    NuggetScene nuggets(fixture.env.allocator);
    REQUIRE(nuggets.ready);
    const AssetId id = TestMaterialId(MaterialNumber);
    REQUIRE(MakePrimitiveDataMaterial(fixture, id, "/Game/Ignis/M_PrimitiveData", DataIndex));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, id) &&
            UseMaterial(fixture, CornellPart::Back, id));
    BakeExtractResult first;
    REQUIRE(ExtractCached(fixture, nuggets, first));
    for (const auto& item : cases) {
        REQUIRE(fixture.EditPart(item.part, [&](StaticMeshComponent& mesh) noexcept {
            return mesh.SetCustomPrimitiveDataFloat(item.index, 0.25f);
        }));
        BakeExtractResult cached;
        REQUIRE(ExtractCached(fixture, nuggets, cached));
        BakeExtractResult plain;
        REQUIRE(fixture.Extract(plain).IsOk());
        CHECK(cached.surfaceStats.surfaces - cached.surfaceStats.cached == item.evaluated);
        CHECK(RevisionOf(cached) == RevisionOf(plain));
    }
}

} // namespace bake_surface_nugget_tests_file
