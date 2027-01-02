// 유효성 provider 시험이다(Docs/Design/Ignis 14.9.10절 "유효성" — IG4b2): 추출한 지문과의 비교,
// 모르는 에셋의 대기열과 Revision, 저장하지 않은 편집·저장·열고 닫기의 다시 읽기, 읽을 수 없는
// 에셋의 Warning, 잠깐 읽을 수 없는 에셋, 조명 자료 패키지에서 읽는 판정 테이블.
#include "ExtractBothWays.h"
#include "../Private/Fingerprint/BakeFingerprints.h"
#include "IgnisExtractFixture.h"
#include "IgnisSplineMeshFixture.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Ignis/IgnisValidityProvider.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/StaticLightingModule.h>
#include <StaticLightingWorld/LightBakeInstanceQuery.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

using namespace rocks;
namespace ignis_validity_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

namespace {

constexpr AssetId LightingDataId{Guid{0x4c49544441544100ull, 1}};
constexpr AssetId MissingLightingData{Guid{0x4c49544441544100ull, 2}};
constexpr StringView LightingDataPath = "/Game/Ignis/CornellBox_BuiltData";
constexpr LightBakeKey BakedInstance{0x77, 1};
constexpr LightBakeKey BakedLight{0x77, 2};
constexpr uint64 BakedPrint = 0x1234;
constexpr uint64 RebakedPrint = 0x5678;
constexpr int32 EditedResolution = 48;
constexpr Vec3d MovedPlace(12.0, 34.0, 56.0);

// provider의 Warning을 센다.
class IgnisWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && event.category == StringView("Ignis")) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 시험 구간의 로그(Manual 모드)다. sink는 LogSystem보다 먼저 선언한다.
struct ValidityLogs {
    ValidityLogs() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    IgnisWarningCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 추출 결과에서 part 인스턴스의 지문을 가진 저장 항목이다.
LightmapInstanceEntry EntryOf(Fixture& fixture, const BakeExtractResult& result,
                              CornellPart part) noexcept {
    LightmapInstanceEntry entry(fixture.env.allocator);
    entry.key = fixture.PartKey(part);
    for (usize index = 0; index < result.scene.instances.Size(); ++index) {
        if (result.scene.instances[index].key == entry.key) {
            entry.lod = result.scene.instances[index].lod;
            entry.inputFingerprint = result.instanceFingerprints[index];
            break;
        }
    }

    CHECK(entry.inputFingerprint != 0);
    return entry;
}

bool ExtractPrints(Fixture& fixture, BakeExtractResult& out) noexcept {
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    return ExtractBothWays(fixture.GetWorld(), options, out, fixture.cache).IsOk() &&
           out.status == BakeExtractStatus::Ok;
}

bool SetPartMesh(Fixture& fixture, CornellPart part, AssetId mesh) noexcept {
    SoftObjectRef<StaticMesh> reference(fixture.env.allocator);
    return reference.TryAssign(mesh, "").IsOk() &&
           fixture.EditPart(part, [&](StaticMeshComponent& component) noexcept {
               return component.SetStaticMesh(reference);
           });
}

bool EditMeshResolution(Fixture& fixture, AssetId mesh, int32 resolution) noexcept {
    return EditAsset<StaticMesh>(fixture, mesh, [resolution](StaticMesh& value) noexcept {
        value.lightMapResolution = resolution;
    });
}

// 조명 자료의 판정 재료를 print로 쓴다.
bool WriteLighting(Fixture& fixture, uint64 print) noexcept {
    bool written = false;
    const bool edited = EditAsset<LevelLightingData>(
        fixture, LightingDataId, [&](LevelLightingData& data) noexcept {
            data.fingerprintVersion = bake_extract::BakeFingerprintVersion;
            data.instances.Clear();
            data.lights.Clear();
            auto instance = data.instances.TryEmplaceBack(fixture.env.allocator);
            LightBakeLightEntry light;
            light.key = BakedLight;
            light.inputFingerprint = print;
            if (!instance || !data.lights.TryPushBack(light)) {
                return;
            }

            instance.Value()->key = BakedInstance;
            instance.Value()->inputFingerprint = print;
            written = instance.Value()->relevantStaticLights.TryPushBack(BakedLight).IsOk();
        });
    return edited && written;
}

} // namespace

// 추출한 지문과 지금 값의 지문이 같다. 모르는 메시는 유효로 답하고 Update가 읽는다. 컴포넌트가
// 바뀌면 바로, 메시가 바뀌면 다음 Update부터 그 인스턴스만 무효다.
TEST(IgnisValidity_ComparesWithExtraction) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(ExtractPrints(fixture, result));
    World& world = fixture.GetWorld();
    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.FingerprintVersion() == bake_extract::BakeFingerprintVersion);
    const LightmapInstanceEntry floor = EntryOf(fixture, result, CornellPart::Floor);
    const LightmapInstanceEntry block = EntryOf(fixture, result, CornellPart::ShortBlock);
    const ObjectHandle floorMesh = fixture.box.meshes[static_cast<usize>(CornellPart::Floor)];
    const ObjectHandle blockMesh = fixture.box.meshes[static_cast<usize>(CornellPart::ShortBlock)];
    LightmapInstanceEntry stale = EntryOf(fixture, result, CornellPart::Floor);
    ++stale.inputFingerprint;

    // 아직 모른다. hook 함수는 읽지 않는다.
    CHECK(provider.IsInstanceValid(world, floorMesh, stale));
    CHECK(provider.PendingCount() == 1u && provider.ReadCount() == 0u);
    CHECK(provider.Revision() == 0u);
    provider.Update();
    CHECK(provider.PendingCount() == 0u && provider.ReadCount() == 1u);
    CHECK(provider.Revision() == 1u);
    CHECK(!provider.IsInstanceValid(world, floorMesh, stale));
    CHECK(provider.IsInstanceValid(world, floorMesh, floor));
    CHECK(provider.IsInstanceValid(world, blockMesh, block));

    // 지문이 없는 항목은 견주지 않는다.
    stale.inputFingerprint = 0;
    CHECK(provider.IsInstanceValid(world, floorMesh, stale));

    // 컴포넌트 값은 부를 때마다 읽는다.
    REQUIRE(fixture.EditPart(CornellPart::ShortBlock, [](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(MovedPlace);
    }));
    CHECK(!provider.IsInstanceValid(world, blockMesh, block));
    CHECK(provider.IsInstanceValid(world, floorMesh, floor));

    // 광원도 추출과 같은 값을 본다.
    REQUIRE(result.scene.lights.Size() == 1);
    LightBakeLightEntry light;
    light.key = result.scene.lights[0].key;
    light.inputFingerprint = result.lightFingerprints[0];
    CHECK(light.key == fixture.KeyOf(fixture.box.light));
    CHECK(provider.IsLightValid(world, fixture.box.light, light));
    ++light.inputFingerprint;
    CHECK(!provider.IsLightValid(world, fixture.box.light, light));

    // 저장하지 않은 메시 편집을 잡는다. 읽기 전에는 옛 키로 답한다.
    REQUIRE(EditMeshResolution(fixture, fixture.mesh, EditedResolution));
    CHECK(provider.IsInstanceValid(world, floorMesh, floor));
    provider.Update();
    CHECK(provider.Revision() == 2u && provider.ReadCount() == 2u);
    CHECK(!provider.IsInstanceValid(world, floorMesh, floor));
    // 세대만 오르고 모양이 같으면 다시 읽되 알리지 않는다.
    REQUIRE(fixture.set.MarkDirty(fixture.mesh).IsOk());
    provider.Update();
    CHECK(provider.Revision() == 2u && provider.ReadCount() == 3u);
    provider.Update();
    CHECK(provider.ReadCount() == 3u);

    // 메시를 비우면 무효다.
    REQUIRE(SetPartMesh(fixture, CornellPart::Floor, AssetId{}));
    CHECK(!provider.IsInstanceValid(world, floorMesh, floor));
}

// 휘는 메시: 곡선을 바꾸면 무효이고 되돌리면 유효하다. 추출과 같은 키를 만든다는 뜻이다.
TEST(IgnisValidity_SplineMesh) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const ObjectHandle spline = SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 1);
    REQUIRE(!spline.IsNull());
    BakeExtractResult result;
    REQUIRE(ExtractPrints(fixture, result));
    const BakeInstance* instance = FindInstance(result, fixture.KeyOf(spline));
    REQUIRE(instance != nullptr);
    LightmapInstanceEntry entry(fixture.env.allocator);
    entry.key = instance->key;
    entry.inputFingerprint =
        result.instanceFingerprints[static_cast<usize>(instance - result.scene.instances.Data())];
    REQUIRE(entry.inputFingerprint != 0);

    World& world = fixture.GetWorld();
    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.IsInstanceValid(world, spline, entry));
    provider.Update();
    CHECK(provider.PendingCount() == 0u);
    CHECK(provider.IsInstanceValid(world, spline, entry));

    const auto setRoll = [&](double roll) noexcept {
        return fixture.Edit<SplineMeshComponent>(
            spline, [&](SplineMeshComponent& value) noexcept { return value.SetEndRoll(roll); });
    };
    REQUIRE(setRoll(1.0));
    CHECK(!provider.IsInstanceValid(world, spline, entry));
    REQUIRE(setRoll(RampSpline().endRoll));
    CHECK(provider.IsInstanceValid(world, spline, entry));
}

// ISM의 항목 하나가 인스턴스 모두를 대신한다(14.8.12절): 어느 것을 옮기거나 더하거나 지워도
// 떨어지고, 되돌리면 살아난다.
TEST(IgnisValidity_InstancedMesh) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const auto at = [](double x) noexcept {
        return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d(5.0, 5.0, 5.0));
    };
    const Transform placed[] = {at(0.0), at(20.0), at(40.0)};
    const ObjectHandle ism = fixture.SpawnIsm(fixture.scene.level, MovedPlace, placed);
    REQUIRE(!ism.IsNull());
    BakeExtractResult result;
    REQUIRE(ExtractPrints(fixture, result));
    LightmapInstanceEntry entry(fixture.env.allocator);
    entry.key = fixture.KeyOf(ism);
    usize entries = 0;
    for (usize index = 0; index < result.scene.instances.Size(); ++index) {
        if (result.scene.instances[index].key == entry.key &&
            result.instanceFingerprints[index] != 0) {
            entry.inputFingerprint = result.instanceFingerprints[index];
            ++entries;
        }
    }

    REQUIRE(entries == 1);

    World& world = fixture.GetWorld();
    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.IsInstanceValid(world, ism, entry));
    provider.Update();
    CHECK(provider.PendingCount() == 0u);
    CHECK(provider.IsInstanceValid(world, ism, entry));

    const auto edit = [&](auto&& change) noexcept {
        CHECK(fixture.Edit<InstancedStaticMeshComponent>(ism, change));
        const bool isValid = provider.IsInstanceValid(world, ism, entry);
        // 렌더 장면이 묻는 길도 같은 답이다.
        LightBakeInstanceQuery query;
        query.component = ism;
        query.mesh = fixture.mesh;
        CHECK(fixture.Edit<InstancedStaticMeshComponent>(
            ism, [&query](InstancedStaticMeshComponent& mesh) noexcept {
                query.placedHash = mesh.BakedPlacementHash();
                return Result<void>::Success();
            }));
        CHECK(provider.AreInstancesValid(world, query, entry) == isValid);
        return isValid;
    };
    using Mesh = InstancedStaticMeshComponent;
    CHECK(!edit([&](Mesh& mesh) noexcept { return mesh.UpdateInstanceTransform(2, at(41.0)); }));
    CHECK(edit([&](Mesh& mesh) noexcept { return mesh.UpdateInstanceTransform(2, at(40.0)); }));
    CHECK(!edit([](Mesh& mesh) noexcept { return mesh.RemoveInstance(2); }));
    CHECK(edit([&](Mesh& mesh) noexcept {
        auto added = mesh.AddInstance(at(40.0));
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }));
    // 그늘과 상관없는 값이다.
    CHECK(edit([](Mesh& mesh) noexcept { return mesh.SetNumCustomDataFloats(1); }));
    CHECK(!edit([](Mesh& mesh) noexcept { return mesh.SetRelativeLocation(Vec3d()); }));
}

// 닫힌 메시는 잠깐 열어 읽고 닫는다. 저장·열기·닫기만으로는 모양이 같으므로 답이 그대로이고, 열고
// 닫기만 하면 다시 읽지도 않는다.
TEST(IgnisValidity_SavedMesh) {
    TempProject root("ignis-validity");
    REQUIRE(root.made);
    Fixture fixture(&root);
    REQUIRE(fixture.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(fixture.project.layout, 0).IsOk());
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(ExtractPrints(fixture, result));
    const LightmapInstanceEntry floor = EntryOf(fixture, result, CornellPart::Floor);
    const ObjectHandle component = fixture.box.meshes[static_cast<usize>(CornellPart::Floor)];
    World& world = fixture.GetWorld();
    REQUIRE(fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    const usize open = fixture.set.Count();

    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.IsInstanceValid(world, component, floor));
    provider.Update();
    CHECK(provider.ReadCount() == 1u && provider.Revision() == 1u);
    CHECK(fixture.set.Count() == open && fixture.set.Find(fixture.mesh) == nullptr);
    CHECK(provider.IsInstanceValid(world, component, floor));

    REQUIRE(fixture.set.Open(fixture.mesh));
    provider.Update();
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    provider.Update();
    CHECK(provider.ReadCount() == 1u && provider.Revision() == 1u);

    // 고쳐 저장하고 닫으면 파일 지문이 다르다.
    REQUIRE(EditMeshResolution(fixture, fixture.mesh, EditedResolution));
    REQUIRE(fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    provider.Update();
    CHECK(provider.ReadCount() == 2u && provider.Revision() == 2u);
    CHECK(!provider.IsInstanceValid(world, component, floor));
    CHECK(fixture.set.Find(fixture.mesh) == nullptr);
}

// 여러 메시를 나눠 읽어도 다 읽은 뒤에 Revision이 한 번 오른다. 돌아보는 상한이 작아도 몇 번 안에
// 모두 본다.
TEST(IgnisValidity_ReadsWithinBudget) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(ExtractPrints(fixture, result));
    World& world = fixture.GetWorld();
    const LightmapInstanceEntry floor = EntryOf(fixture, result, CornellPart::Floor);
    const ObjectHandle component = fixture.box.meshes[static_cast<usize>(CornellPart::Floor)];
    constexpr uint64 MeshCount = 3;
    AssetId meshes[MeshCount];
    for (uint64 index = 0; index < MeshCount; ++index) {
        BakeTestMeshSpec spec;
        const StringView paths[MeshCount] = {"/Game/Ignis/CubeA", "/Game/Ignis/CubeB",
                                             "/Game/Ignis/CubeC"};
        spec.path = paths[index];
        spec.variant = index + 1;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        meshes[index] = made.Value();
    }

    IgnisValidityProvider provider(fixture.set);
    for (const AssetId& mesh : meshes) {
        REQUIRE(SetPartMesh(fixture, CornellPart::Floor, mesh));
        CHECK(provider.IsInstanceValid(world, component, floor));
    }

    CHECK(provider.PendingCount() == MeshCount);
    for (uint64 index = 0; index < MeshCount; ++index) {
        CHECK(provider.Revision() == 0u);
        provider.Update(1);
        CHECK(provider.ReadCount() == index + 1);
    }

    CHECK(provider.Revision() == 1u && provider.PendingCount() == 0u);

    REQUIRE(EditMeshResolution(fixture, meshes[MeshCount - 1], EditedResolution));
    for (uint64 index = 0; index < MeshCount; ++index) {
        provider.Update(1, 1);
    }

    CHECK(provider.Revision() == 2u && provider.ReadCount() == MeshCount + 1);
}

// 메시의 LOD 그룹은 호스트 프로필에서 찾는다. 굽기와 같은 프로필이면 유효하고, 보정이 다르면
// 무효다. 그룹이 없는 메시는 프로필을 묻지 않는다.
TEST(IgnisValidity_LodGroup) {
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
    World& world = fixture.GetWorld();
    const ObjectHandle component = fixture.box.meshes[static_cast<usize>(CornellPart::Floor)];
    uint32 asked = 0;
    ErrorCode failure = ErrorCode::None;
    const auto profile = [&asked, &failure, &fixture]() noexcept {
        ++asked;
        return failure == ErrorCode::None ? Result<const TargetProfile*>::Success(&fixture.profile)
                                          : Result<const TargetProfile*>::Failure(failure);
    };
    using HostProfile = IgnisValidityProvider::HostProfile;

    BakeExtractResult plain;
    REQUIRE(ExtractPrints(fixture, plain));
    const LightmapInstanceEntry before = EntryOf(fixture, plain, CornellPart::Floor);
    {
        IgnisValidityProvider provider(fixture.set, HostProfile::CreateLambda(profile));
        CHECK(provider.IsInstanceValid(world, component, before));
        provider.Update();
        CHECK(asked == 0 && provider.IsInstanceValid(world, component, before));
    }

    REQUIRE(EditAsset<StaticMesh>(
        fixture, fixture.mesh, [&](StaticMesh& mesh) noexcept { mesh.lodGroup = name.Value(); }));
    BakeExtractResult grouped;
    REQUIRE(ExtractPrints(fixture, grouped));
    const LightmapInstanceEntry after = EntryOf(fixture, grouped, CornellPart::Floor);
    CHECK(after.inputFingerprint != before.inputFingerprint);
    {
        IgnisValidityProvider provider(fixture.set, HostProfile::CreateLambda(profile));
        CHECK(provider.IsInstanceValid(world, component, after));
        provider.Update();
        CHECK(asked == 1 && provider.IsInstanceValid(world, component, after));
        CHECK(!provider.IsInstanceValid(world, component, before));
    }

    // 프로필을 주지 않으면 보정이 없는 것으로 본다.
    {
        IgnisValidityProvider provider(fixture.set);
        CHECK(provider.IsInstanceValid(world, component, before));
        provider.Update();
        CHECK(provider.IsInstanceValid(world, component, before));
        CHECK(!provider.IsInstanceValid(world, component, after));
    }

    // 설정이 잘못되어 프로필을 읽지 못하면 맞는지 알 수 없는 메시다.
    failure = ErrorCode::InvalidArgument;
    {
        IgnisValidityProvider provider(fixture.set, HostProfile::CreateLambda(profile));
        CHECK(provider.IsInstanceValid(world, component, after));
        provider.Update();
        CHECK(asked == 2 && !provider.IsInstanceValid(world, component, after));
    }

    // 잠깐의 실패면 무효로 보지 않고, 조금 뒤에 다시 읽어 판정한다.
    failure = ErrorCode::OutOfMemory;
    IgnisValidityProvider provider(fixture.set, HostProfile::CreateLambda(profile));
    CHECK(provider.IsInstanceValid(world, component, before));
    provider.Update();
    CHECK(asked == 3 && provider.IsInstanceValid(world, component, before));
    failure = ErrorCode::None;
    for (uint32 update = 0; update < IgnisValidityProvider::RetryUpdates; ++update) {
        provider.Update();
    }

    CHECK(asked == 4 && provider.IsInstanceValid(world, component, after));
    CHECK(!provider.IsInstanceValid(world, component, before));
}

// 읽을 수 없는 메시를 쓰는 인스턴스는 무효이고 Warning은 한 번이다. 읽을 수 없는 조명 자료는
// 테이블이 없다(등록부가 유효로 본다).
TEST(IgnisValidity_UnreadableAssets) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ValidityLogs logs;
    REQUIRE(logs.started);
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(ExtractPrints(fixture, result));
    World& world = fixture.GetWorld();
    const LightmapInstanceEntry floor = EntryOf(fixture, result, CornellPart::Floor);
    const ObjectHandle component = fixture.box.meshes[static_cast<usize>(CornellPart::Floor)];
    REQUIRE(SetPartMesh(fixture, CornellPart::Floor, MissingMesh));
    const uint32 before = logs.Warnings();
    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.IsInstanceValid(world, component, floor));
    provider.Update();
    CHECK(!provider.IsInstanceValid(world, component, floor));
    CHECK(provider.Revision() == 1u);
    CHECK(logs.Warnings() == before + 1);
    provider.Update();
    provider.Update();
    CHECK(provider.ReadCount() == 1u && logs.Warnings() == before + 1);

    CHECK(provider.FindTable(MissingLightingData) == nullptr);
    provider.Update();
    CHECK(provider.FindTable(MissingLightingData) == nullptr);
    CHECK(logs.Warnings() == before + 2);
    // 없는 자료는 답을 바꾸지 않는다.
    CHECK(provider.Revision() == 1u);
}

// 다른 프로그램이 파일을 쥐어 잠깐 읽을 수 없으면 앞선 답을 두고, 정한 횟수의 Update 뒤에 다시
// 읽는다. Warning은 읽을 수 있게 될 때까지 한 번이다.
TEST(IgnisValidity_RetriesBusyAssets) {
    TempProject root("ignis-validity-busy");
    REQUIRE(root.made);
    Fixture fixture(&root);
    REQUIRE(fixture.ready);
    ValidityLogs logs;
    REQUIRE(logs.started);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(fixture.project.layout, 0).IsOk());
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(ExtractPrints(fixture, result));
    const LightmapInstanceEntry floor = EntryOf(fixture, result, CornellPart::Floor);
    LightmapInstanceEntry stale = EntryOf(fixture, result, CornellPart::Floor);
    ++stale.inputFingerprint;
    const ObjectHandle component = fixture.box.meshes[static_cast<usize>(CornellPart::Floor)];
    World& world = fixture.GetWorld();
    REQUIRE(fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    const uint32 before = logs.Warnings();
    MemoryFaults& faults = fixture.project.files.faults;
    const auto holdFiles = [&faults](bool held) noexcept {
        faults.openRead = held ? MemoryBusy : platform::FileStatus{};
        faults.readSuffix = held ? EditorPackageExtension.Data() : nullptr;
    };

    // 처음부터 읽을 수 없으면 모르는 에셋처럼 유효하다.
    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.IsInstanceValid(world, component, stale));
    holdFiles(true);
    provider.Update();
    CHECK(provider.ReadCount() == 1u && provider.Revision() == 0u);
    CHECK(provider.IsInstanceValid(world, component, stale));
    CHECK(logs.Warnings() == before + 1);
    // 다시 읽을 때까지 쉰다.
    CHECK(provider.PendingCount() == 0u);
    for (uint32 update = 1; update < IgnisValidityProvider::RetryUpdates; ++update) {
        provider.Update();
    }

    CHECK(provider.ReadCount() == 1u);
    provider.Update();
    CHECK(provider.ReadCount() == 2u && logs.Warnings() == before + 1);
    holdFiles(false);
    for (uint32 update = 0; update < IgnisValidityProvider::RetryUpdates; ++update) {
        provider.Update();
    }

    CHECK(provider.ReadCount() == 3u && provider.Revision() == 1u);
    CHECK(provider.IsInstanceValid(world, component, floor));
    CHECK(!provider.IsInstanceValid(world, component, stale));

    // 아는 에셋이 바뀐 순간에 잠겨 있으면 앞선 값으로 답하다가 새 값을 읽는다.
    REQUIRE(EditMeshResolution(fixture, fixture.mesh, EditedResolution));
    REQUIRE(fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    holdFiles(true);
    provider.Update();
    CHECK(provider.ReadCount() == 4u && provider.Revision() == 1u);
    CHECK(provider.IsInstanceValid(world, component, floor));
    CHECK(logs.Warnings() == before + 2);
    holdFiles(false);
    for (uint32 update = 0; update < IgnisValidityProvider::RetryUpdates; ++update) {
        provider.Update();
    }

    CHECK(provider.ReadCount() == 5u && provider.Revision() == 2u);
    CHECK(!provider.IsInstanceValid(world, component, floor));
}

// 저장한 조명 자료의 에디터 패키지에서 EditorOnly 칸까지 읽는다. 다시 저장하면 새 테이블이다.
TEST(IgnisValidity_TableFromSavedPackage) {
    TempProject root("ignis-validity-table");
    REQUIRE(root.made);
    Fixture fixture(&root);
    REQUIRE(fixture.ready);
    REQUIRE(RegisterStaticLightingTypes(fixture.env.modules));
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(fixture.project.layout, 0).IsOk());
    auto path = ParseLogicalPath(fixture.env.allocator, LightingDataPath);
    REQUIRE(static_cast<bool>(path));
    REQUIRE(
        fixture.set.Create(path.Value(), GeneratedType<LevelLightingData>::Id(), LightingDataId));
    REQUIRE(WriteLighting(fixture, BakedPrint));
    REQUIRE(fixture.set.Save(LightingDataId, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(LightingDataId).IsOk());

    IgnisValidityProvider provider(fixture.set);
    CHECK(provider.FindTable(LightingDataId) == nullptr);
    provider.Update();
    CHECK(provider.Revision() == 1u);
    const LightingValidityTable* table = provider.FindTable(LightingDataId);
    REQUIRE(table != nullptr);
    CHECK(table->FingerprintVersion() == provider.FingerprintVersion());
    const LightmapInstanceEntry* instance = table->FindInstance(BakedInstance, 0);
    REQUIRE(instance != nullptr);
    CHECK(instance->inputFingerprint == BakedPrint);
    REQUIRE(instance->relevantStaticLights.Size() == 1u);
    CHECK(instance->relevantStaticLights[0] == BakedLight);
    REQUIRE(table->FindLight(BakedLight) != nullptr);
    CHECK(table->FindLight(BakedLight)->inputFingerprint == BakedPrint);

    REQUIRE(WriteLighting(fixture, RebakedPrint));
    REQUIRE(fixture.set.Save(LightingDataId, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(LightingDataId).IsOk());
    provider.Update();
    CHECK(provider.Revision() == 2u);
    table = provider.FindTable(LightingDataId);
    REQUIRE(table != nullptr && table->FindInstance(BakedInstance, 0) != nullptr);
    CHECK(table->FindInstance(BakedInstance, 0)->inputFingerprint == RebakedPrint);
}

} // namespace ignis_validity_tests_file
