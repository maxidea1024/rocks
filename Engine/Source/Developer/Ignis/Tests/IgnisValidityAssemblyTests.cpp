// 조립 메시의 유효성 판정 시험이다(Docs/Design/Ignis 14.8.9절 "편집기의 판정" — IG3f): 추출한
// 지문과의 비교, 부품만 고침, 쥐거나 없는 파일, 호스트 프로필, 라이트맵 해상도.
#include "ExtractBothWays.h"
#include "IgnisAssemblyMeshFixture.h"
#include "SavedAssetFixture.h"

#include <Base/InitializerList.h>
#include <Ignis/IgnisValidityProvider.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>

using namespace rocks;
namespace ignis_validity_assembly_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;
using HostProfile = IgnisValidityProvider::HostProfile;

namespace {

constexpr CornellPart Block = CornellPart::ShortBlock;

// 조립 메시를 쓰는 블록의 구운 항목이다. 틀리면 지문이 0이다.
LightmapInstanceEntry BakeBlock(Fixture& fixture) noexcept {
    LightmapInstanceEntry entry(fixture.env.allocator);
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    BakeExtractResult result;
    if (!ExtractBothWays(fixture.GetWorld(), options, result, fixture.cache) ||
        result.status != BakeExtractStatus::Ok) {
        return entry;
    }

    const BakeInstance* instance = FindInstance(result, fixture.PartKey(Block));
    if (instance != nullptr) {
        entry.key = instance->key;
        entry.inputFingerprint =
            result
                .instanceFingerprints[static_cast<usize>(instance - result.scene.instances.Data())];
    }

    return entry;
}

void Wait(IgnisValidityProvider& provider) noexcept {
    for (uint32 update = 0; update < IgnisValidityProvider::RetryUpdates; ++update) {
        provider.Update();
    }
}

} // namespace

// 추출과 같은 키를 만든다. 부품만 고치면 무효이고 되돌리면 유효하다. 라이트맵을 받지 않으므로
// 해상도는 없다.
TEST(IgnisValidity_Assembly) {
    Fixture fixture;
    REQUIRE((fixture.ready && fixture.Build()));
    AssemblyMeshSpec spec;
    spec.displacedPart = true;
    AssemblyMeshAssets assets;
    REQUIRE((MakeAssemblyMesh(fixture, assets, spec) && UseMesh(fixture, Block, assets.root)));
    const LightmapInstanceEntry entry = BakeBlock(fixture);
    REQUIRE(entry.inputFingerprint != 0);
    World& world = fixture.GetWorld();
    const ObjectHandle block = fixture.box.meshes[static_cast<usize>(Block)];
    IgnisValidityProvider provider(fixture.set);
    LightmapInstanceEntry stale(fixture.env.allocator);
    stale.key = entry.key;
    stale.inputFingerprint = entry.inputFingerprint + 1;
    CHECK(provider.IsInstanceValid(world, block, stale));
    provider.Update();
    CHECK((provider.Revision() == 1u && provider.ReadCount() == 1u));
    CHECK(provider.IsInstanceValid(world, block, entry));
    CHECK(!provider.IsInstanceValid(world, block, stale));
    CHECK(!provider.FindLightmapResolution(assets.root).HasValue());
    provider.Update();
    CHECK(provider.ReadCount() == 1u);

    REQUIRE(ScaleSource(fixture, assets.part, 2.0));
    provider.Update();
    CHECK((provider.Revision() == 2u && provider.ReadCount() == 2u));
    CHECK(!provider.IsInstanceValid(world, block, entry));
    REQUIRE(ScaleSource(fixture, assets.part, 1.0));
    provider.Update();
    CHECK((provider.Revision() == 3u && provider.IsInstanceValid(world, block, entry)));

    // 높이 그림의 텍셀은 원본 자료가 달라야 달라진 것이다. 표시만 바뀌면 다시 읽고 알리지 않는다.
    REQUIRE(fixture.set.MarkDirty(assets.height).IsOk());
    provider.Update();
    CHECK((provider.Revision() == 3u && provider.ReadCount() == 4u));

    // 부품을 떼면 라이트맵을 받는 보통 메시다.
    REQUIRE(EditAsset<StaticMesh>(fixture, assets.root, [](StaticMesh& mesh) noexcept {
        mesh.assembly.attachments.Clear();
    }));
    provider.Update();
    CHECK(provider.Revision() == 4u);
    CHECK(provider.FindLightmapResolution(assets.root).HasValue());
    CHECK(!provider.IsInstanceValid(world, block, entry));
}

// 원본이 없는 부품이면 무효다. 부품을 고치면 메시를 고치지 않아도 다시 읽는다.
TEST(IgnisValidity_AssemblyBrokenPart) {
    Fixture fixture;
    REQUIRE((fixture.ready && fixture.Build()));
    AssemblyMeshSpec spec;
    spec.emptyPart = true;
    AssemblyMeshAssets assets;
    REQUIRE((MakeAssemblyMesh(fixture, assets, spec) && UseMesh(fixture, Block, assets.root)));
    World& world = fixture.GetWorld();
    const ObjectHandle block = fixture.box.meshes[static_cast<usize>(Block)];
    LightmapInstanceEntry any(fixture.env.allocator);
    any.key = fixture.PartKey(Block);
    any.inputFingerprint = 1;
    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.IsInstanceValid(world, block, any));
    provider.Update();
    CHECK((provider.Revision() == 1u && !provider.IsInstanceValid(world, block, any)));
    REQUIRE(GiveSource(fixture, assets.part));
    const LightmapInstanceEntry entry = BakeBlock(fixture);
    REQUIRE(entry.inputFingerprint != 0);
    provider.Update();
    CHECK((provider.Revision() == 2u && provider.IsInstanceValid(world, block, entry)));
}

// 부품이나 높이 그림의 파일을 다른 프로그램이 쥐고 있으면 앞선 답을 두고 다시 읽는다. 없던 부품은
// 파일이 생기면 읽는다.
TEST(IgnisValidity_AssemblyFiles) {
    SavedAssetFixture saved("ignis-validity-assembly");
    REQUIRE(saved.ready);
    Fixture& fixture = saved.fixture;
    REQUIRE(fixture.Build());
    AssemblyMeshSpec spec;
    spec.displacedPart = true;
    AssemblyMeshAssets assets;
    REQUIRE((MakeAssemblyMesh(fixture, assets, spec) && UseMesh(fixture, Block, assets.root)));
    const LightmapInstanceEntry entry = BakeBlock(fixture);
    REQUIRE(entry.inputFingerprint != 0);
    const AssetId files[] = {assets.root, assets.part, assets.height};
    REQUIRE(saved.Store(files));
    const usize open = fixture.set.Count();
    World& world = fixture.GetWorld();
    const ObjectHandle block = fixture.box.meshes[static_cast<usize>(Block)];
    LightmapInstanceEntry stale(fixture.env.allocator);
    stale.key = entry.key;
    stale.inputFingerprint = entry.inputFingerprint + 1;
    MemoryFaults& faults = fixture.project.files.faults;
    for (const char* file : {"AssemblyPart.rasset", "AssemblyHeight.rasset"}) {
        IgnisValidityProvider provider(fixture.set);
        CHECK(provider.IsInstanceValid(world, block, stale));
        faults.openRead = MemoryBusy;
        faults.readSuffix = file;
        provider.Update();
        // 아직 모르는 에셋이라 유효로 답한다.
        CHECK((provider.ReadCount() == 1u && provider.Revision() == 0u));
        CHECK(provider.IsInstanceValid(world, block, stale));
        faults.openRead = platform::FileStatus{};
        faults.readSuffix = nullptr;
        Wait(provider);
        CHECK((provider.ReadCount() == 2u && provider.Revision() == 1u));
        CHECK(provider.IsInstanceValid(world, block, entry));
        CHECK(!provider.IsInstanceValid(world, block, stale));
        CHECK(fixture.set.Count() == open);
    }

    IgnisValidityProvider provider(fixture.set);
    REQUIRE(saved.RemoveFile(AssemblyPartName));
    CHECK(provider.IsInstanceValid(world, block, entry));
    provider.Update();
    CHECK((provider.Revision() == 1u && !provider.IsInstanceValid(world, block, entry)));
    provider.Update();
    CHECK(provider.ReadCount() == 1u);
    REQUIRE(saved.RestoreFile(AssemblyPartName));
    provider.Update();
    CHECK((provider.Revision() == 2u && provider.IsInstanceValid(world, block, entry)));

    // 없는 높이 그림이면 밀지 않은 모양이라 지문이 다르다.
    REQUIRE(saved.RemoveFile(AssemblyHeightName));
    provider.Update();
    CHECK(!provider.IsInstanceValid(world, block, entry));
    REQUIRE(saved.RestoreFile(AssemblyHeightName));
    provider.Update();
    CHECK(provider.IsInstanceValid(world, block, entry));

    // 손상된 부품은 고칠 때까지 무효이고, 되풀이해 읽지 않는다.
    REQUIRE(saved.DamageFile(AssemblyPartName));
    provider.Update();
    CHECK(!provider.IsInstanceValid(world, block, entry));
    const uint64 reads = provider.ReadCount();
    Wait(provider);
    provider.Update();
    CHECK(provider.ReadCount() == reads);
    CHECK(fixture.set.Count() == open);
}

// 부품의 LOD 그룹은 호스트 프로필에서 찾는다. 그룹이 없으면 프로필을 읽지 못해도 판정한다.
TEST(IgnisValidity_AssemblyLodGroup) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    MeshLodGroup half(fixture.env.allocator);
    half.basePercentTrianglesScale = 0.5f;
    String key(fixture.env.allocator);
    REQUIRE(key.TryAssign("Half"));
    REQUIRE(fixture.profile.meshLodGroups.InsertOrAssign(Move(key), Move(half)).IsOk());
    NamePool* names = fixture.set.Registry().Names();
    REQUIRE(names != nullptr);
    auto name = names->TryIntern("Half");
    REQUIRE(name);
    REQUIRE(fixture.Build());
    AssemblyMeshSpec spec;
    spec.partUvs = BakeTestUvs::Sphere;
    AssemblyMeshAssets assets;
    REQUIRE((MakeAssemblyMesh(fixture, assets, spec) && UseMesh(fixture, Block, assets.root)));
    World& world = fixture.GetWorld();
    const ObjectHandle block = fixture.box.meshes[static_cast<usize>(Block)];
    uint32 asked = 0;
    ErrorCode failure = ErrorCode::InvalidArgument;
    const auto profile = [&asked, &failure, &fixture]() noexcept {
        ++asked;
        return failure == ErrorCode::None ? Result<const TargetProfile*>::Success(&fixture.profile)
                                          : Result<const TargetProfile*>::Failure(failure);
    };
    const LightmapInstanceEntry whole = BakeBlock(fixture);
    REQUIRE(whole.inputFingerprint != 0);
    IgnisValidityProvider provider(fixture.set, HostProfile::CreateLambda(profile));
    CHECK(provider.IsInstanceValid(world, block, whole));
    provider.Update();
    CHECK((asked == 0 && provider.IsInstanceValid(world, block, whole)));

    REQUIRE(EditAsset<StaticMesh>(
        fixture, assets.part, [&](StaticMesh& mesh) noexcept { mesh.lodGroup = name.Value(); }));
    const LightmapInstanceEntry reduced = BakeBlock(fixture);
    REQUIRE(reduced.inputFingerprint != 0);
    CHECK(reduced.inputFingerprint != whole.inputFingerprint);
    provider.Update();
    CHECK((asked == 1 && !provider.IsInstanceValid(world, block, reduced)));
    // 잠깐의 실패면 앞선 답을 두고 다시 묻는다.
    failure = ErrorCode::OutOfMemory;
    REQUIRE(fixture.set.MarkDirty(assets.part).IsOk());
    provider.Update();
    CHECK(asked == 2);
    failure = ErrorCode::None;
    Wait(provider);
    CHECK((asked == 3 && provider.IsInstanceValid(world, block, reduced)));
    CHECK(!provider.IsInstanceValid(world, block, whole));
}

} // namespace ignis_validity_assembly_tests_file
