#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"

#include <AssetCommandlets/AssetCookCommandlet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/PhysicsAssetCook.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <UnrealExchange/ExchangeSkeletalMesh.h>
#include <stdio.h>

// 천 golden 묶음(Tests/Bundles/GoldenCloth.rxbundle — UE에서 만든 실제 천, Docs/Design/
// UnrealExchange 12.3절·20.2절 7번) 시험이다: 스킨 메시 변환(천 셋의 이름·설정·시뮬레이션 메시·
// 칠한 map·lodMap과 LOD 바인딩 — 바인딩이 가리키는 묶음의 삼각형 수로 섹션 번호 대응까지 본다),
// 공유 설정 참조가 가리킬 곳이 없는 문서의 거부, asset-import-unreal → 재임포트 → asset-cook →
// asset-load-cooked. 묶음 판정(CheckBundle)은 ExchangeExternalBundleTests가 한다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_cloth_golden_tests_file {

namespace {

constexpr StringView ClothMeshPath =
    "/Game/RxGoldenCloth/SK_GoldenCloth/SkeletalMeshes/SK_GoldenCloth.SK_GoldenCloth";
constexpr StringView ClothMeshAsset =
    "/Game/Unreal/Game/RxGoldenCloth/SK_GoldenCloth/SkeletalMeshes/SK_GoldenCloth";
constexpr StringView ClothPhysicsPath =
    "/Game/RxGoldenCloth/SK_GoldenCloth/SkeletalMeshes/SK_GoldenCloth_PhysicsAsset."
    "SK_GoldenCloth_PhysicsAsset";
constexpr StringView ClothPhysicsAsset =
    "/Game/Unreal/Game/RxGoldenCloth/SK_GoldenCloth/SkeletalMeshes/SK_GoldenCloth_PhysicsAsset";
constexpr StringView ClothBundle = "GoldenCloth.rxbundle";
// 생성 스크립트(make_cloth_gltf.py·make_golden_content.py)의 값이다: 묶음 순서 몸·망토·치마,
// 삼각형 12·48·32, 천은 Cape·Skirt(LOD 0)·SkirtLow(LOD 1 — UE 섹션 0).
constexpr uint32 CapeGroup = 1;
constexpr uint32 SkirtGroup = 2;
// 치마는 원본 묶음 2이고 UE 섹션(baked 묶음) 0이라 두 번호 체계가 갈린다.
constexpr uint32 SkirtBakedGroup = 0;
constexpr uint32 CapeTriangles = 48;
constexpr uint32 SkirtTriangles = 32;
constexpr float CapeDrop = 40.0f;
constexpr float SkirtDrop = 15.0f;
constexpr usize ClothCount = 3;
constexpr usize ClothMeshLods = 2;
// 셰이더 없는 시험 대상 프로필이다(쿠킹이 셰이더 라이브러리 단계를 부르지 않는다).
constexpr StringView CookProfile = "ClothGolden";

// 스킨 메시와 물리 에셋 쿠킹 처리기다.
struct ClothCook {
    static Result<void> Register(void* state, CookProcessorTable& table) noexcept {
        ClothCook& cook = *static_cast<ClothCook*>(state);
        if (auto skin = RegisterSkeletalMeshCookProcessors(&cook.skin, table); !skin) {
            return skin;
        }

        return RegisterPhysicsAssetCookProcessor(&cook.physics, table);
    }

    SkeletalMeshCookProcessor skin;
    PhysicsAssetCookProcessor physics;
};

struct ClothGolden {
    explicit ClothGolden(Allocator& allocator) noexcept
        : bundle(allocator), bytes(allocator), blobs(allocator) {
    }

    const ExchangeAsset& Asset() const noexcept {
        return bundle.Assets()[index];
    }

    ExchangeBundle bundle;
    uint32 index = ExchangeNoIndex;
    Array<Array<uint8>> bytes;
    Array<Span<const uint8>> blobs;
};

bool OpenClothGolden(Allocator& allocator, ClothGolden& golden) noexcept {
    StringBuilder<512> directory(allocator);
    ExchangeDiagnostics diagnostics(allocator);
    if (!FixtureSourcePath(ClothBundle, directory) ||
        !ReadExchangeBundle(platform::PhysicalFileSystem(), directory.View(), {}, golden.bundle,
                            diagnostics)) {
        return false;
    }

    golden.index = FindAsset(golden.bundle, ClothMeshPath);
    return golden.index != ExchangeNoIndex &&
           LoadBlobs(golden.bundle, golden.index, golden.bytes, golden.blobs);
}

uint32 GroupTriangles(const MeshSource& mesh, uint32 group) noexcept {
    uint32 count = 0;
    for (const uint32 polygon : mesh.TrianglePolygons()) {
        count += mesh.PolygonGroups()[polygon] == group ? 1 : 0;
    }

    return count;
}

// 천 LOD 하나의 칠한 map(MaxDistance 하나 — 높이로 칠해 0부터 drop까지)이다.
bool IsPaintedDrop(const ClothingLod& lod, float drop) noexcept {
    if (lod.weightMaps.Size() != 1 || lod.weightMaps[0].target != ClothWeightTarget::MaxDistance ||
        !lod.weightMaps[0].enabled ||
        lod.weightMaps[0].values.Size() != lod.simMesh.positions.Size()) {
        return false;
    }

    float low = drop;
    float high = 0.0f;
    for (const float value : lod.weightMaps[0].values) {
        low = value < low ? value : low;
        high = value > high ? value : high;
    }

    return low == 0.0f && Near(high, drop);
}

} // namespace

TEST(UnrealExchange_GoldenClothMesh) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        ClothGolden golden(allocator);
        REQUIRE(OpenClothGolden(allocator, golden));
        ExchangeSkeletalMesh mesh(allocator);
        ExchangeMeshFailure failure;
        OrderedMap<String, AssetId> references(allocator);
        const AssetId physicsId{Guid{0x75, 0x76}};
        String physicsPath(allocator);
        REQUIRE(physicsPath.TryAssign(ClothPhysicsPath));
        REQUIRE(references.Insert(Move(physicsPath), physicsId));
        ExchangeSkeletalMeshInput input{&golden.Asset(), golden.blobs.View(), &references,
                                        &env.objects, env.access};
        const bool built = static_cast<bool>(mesh.Build(input, failure));
        if (!built) {
            printf("    golden cloth: code %s detail %llu\n", AssetDiagnosticName(failure.code),
                   static_cast<unsigned long long>(failure.detail));
        }

        REQUIRE(built);
        const SkeletalMeshImportSpec& spec = mesh.Spec();
        REQUIRE(spec.lods.Size() == ClothMeshLods && spec.clothing.Size() == ClothCount);
        CHECK(spec.physicsAsset == physicsId);
        const StringView names[ClothCount] = {"Cape", "Skirt", "SkirtLow"};
        for (usize index = 0; index < ClothCount; ++index) {
            REQUIRE(spec.clothing[index].data != nullptr);
            const ClothingData& cloth = *spec.clothing[index].data;
            auto name = env.names.TryIntern(names[index]);
            REQUIRE(name);
            CHECK(cloth.name == name.Value());
            // 물리 에셋은 Cape만 가리킨다.
            CHECK(spec.clothing[index].physicsAsset == (index == 0 ? physicsId : AssetId{}));
            // 공유 설정은 UE 객체 하나다 — 묶음에는 첫 천에만 펼쳐져 있고 나머지는 참조다.
            CHECK(cloth.sharedConfig.iterationCount == 3 &&
                  cloth.sharedConfig.subdivisionCount == 2);
            REQUIRE(cloth.lods.Size() == 1 && cloth.lodMap.Size() == ClothMeshLods);
            // 원본 메시에 색이 없어 UE가 모두 흰색으로 채웠다.
            const ClothSimMesh& sim = cloth.lods[0].simMesh;
            CHECK(sim.colors.Size() == sim.positions.Size());
            for (const Color& color : sim.colors) {
                CHECK(color == Color::White());
            }
        }

        const ClothingData& cape = *spec.clothing[0].data;
        const ClothingData& skirt = *spec.clothing[1].data;
        const ClothingData& skirtLow = *spec.clothing[2].data;
        CHECK(cape.config.massMode == ClothMassMode::UniformMass &&
              Near(cape.config.uniformMass, 0.25) &&
              Near(cape.config.edgeStiffnessWeighted.low, 0.5) &&
              Near(cape.config.edgeStiffnessWeighted.high, 0.75) &&
              Near(cape.config.gravityScale, 0.5));
        CHECK(skirt.config.massMode == ClothMassMode::Density &&
              Near(skirt.config.frictionCoefficient, 0.4) && Near(skirt.config.gravityScale, 1.0));
        CHECK(Near(skirtLow.config.density, 0.2));
        CHECK(IsPaintedDrop(cape.lods[0], CapeDrop) && IsPaintedDrop(skirt.lods[0], SkirtDrop) &&
              IsPaintedDrop(skirtLow.lods[0], SkirtDrop));
        // UE는 천을 만든 LOD까지만 lodMap을 채운다 — 모자란 칸은 ClothNoLod로 맞춘다.
        CHECK(cape.lodMap[0] == 0 && cape.lodMap[1] == ClothNoLod && skirt.lodMap[0] == 0 &&
              skirt.lodMap[1] == ClothNoLod && skirtLow.lodMap[0] == ClothNoLod &&
              skirtLow.lodMap[1] == 0);

        // 바인딩: UE 섹션 순서(치마가 0번)가 아니라 원본 다각형 묶음 번호다. 삼각형 수가 묶음마다
        // 달라 엉뚱한 묶음이면 어긋난다.
        const SkeletalMeshImportLod& first = spec.lods[0];
        REQUIRE(first.source != nullptr && first.bakedSource == nullptr &&
                first.clothBindings.Size() == 2);
        CHECK(first.clothBindings[0].section == CapeGroup &&
              first.clothBindings[0].dataIndex == 0 && first.clothBindings[0].clothLod == 0);
        CHECK(first.clothBindings[1].section == SkirtGroup &&
              first.clothBindings[1].dataIndex == 1 && first.clothBindings[1].clothLod == 0);
        CHECK(GroupTriangles(*first.source, CapeGroup) == CapeTriangles &&
              GroupTriangles(*first.source, SkirtGroup) == SkirtTriangles &&
              cape.lods[0].simMesh.indices.Size() == usize{CapeTriangles} * 3 &&
              skirt.lods[0].simMesh.indices.Size() == usize{SkirtTriangles} * 3);
        // 생성 LOD는 baked 기록을 빌드하므로 그 묶음(UE 섹션) 번호다.
        const SkeletalMeshImportLod& second = spec.lods[1];
        REQUIRE(second.bakedSource != nullptr && second.clothBindings.Size() == 1);
        CHECK(second.clothBindings[0].section == SkirtBakedGroup &&
              second.clothBindings[0].dataIndex == 2 && second.clothBindings[0].clothLod == 0);
        CHECK(skirtLow.lods[0].simMesh.indices.Size() ==
              usize{GroupTriangles(*second.bakedSource, second.clothBindings[0].section)} * 3);

        // Rocks 필드가 없는 것은 숨은 CCD 칸뿐이다.
        for (const ExchangeSettingWarning& warning : mesh.Warnings()) {
            const bool expected = warning.code == AssetDiagnosticCode::UnsupportedSetting &&
                                  warning.key == "bUseContinuousCollisionDetection";
            if (!expected) {
                printf("    warning %s detail %llu key %.*s\n", AssetDiagnosticName(warning.code),
                       static_cast<unsigned long long>(warning.detail),
                       static_cast<int>(warning.key.ByteCount()), warning.key.Data());
            }

            CHECK(expected);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 공유 설정을 펼친 곳이 문서에 없으면 그 천의 본문 형식 위반이다(조용히 기본값을 쓰지 않는다).
TEST(UnrealExchange_GoldenClothDanglingConfig) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        ClothGolden golden(allocator);
        REQUIRE(OpenClothGolden(allocator, golden));
        const JsonEdit edit{
            "settings.MeshClothingAssets.1.properties.ClothConfigs.1.value.subobject",
            "\"Missing\""};
        EditedAsset edited(allocator);
        REQUIRE(Edit(allocator, golden.Asset(), golden.blobs.View(), Span<const JsonEdit>(&edit, 1),
                     edited));
        ExchangeSkeletalMesh mesh(allocator);
        ExchangeMeshFailure failure;
        ExchangeSkeletalMeshInput input{&edited.asset, edited.blobs.View(), nullptr, &env.objects,
                                        env.access};
        CHECK(mesh.Build(input, failure).Error() == ErrorCode::CorruptData &&
              failure.code == AssetDiagnosticCode::CorruptBundle && failure.detail == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 명령 경로: 새 임포트, 재임포트(같은 값), 쿠킹(천 섹션 렌더 매핑까지 만들고 로드 검증을 넘어야
// 게시한다), 쿠킹 결과 로드.
TEST(UnrealExchange_GoldenClothImport) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ux10a-cloth");
        REQUIRE(scene.ready);
        scene.bundle.Clear();
        REQUIRE(FixtureSourcePath(ClothBundle, scene.bundle));
        Tool tool(allocator);
        const StringView run[] = {scene.bundle.View(), scene.project.View()};
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 3 created, 0 reimported, 0 failed"));
        const StringView info[] = {ClothMeshAsset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        CHECK(tool.Out("sourceLods[0].clothBindings[0].section=1") &&
              tool.Out("sourceLods[0].clothBindings[1].section=2") &&
              tool.Out("sourceLods[1].clothBindings[0].dataIndex=2") &&
              tool.Out(ClothPhysicsAsset));
        String before(allocator);
        REQUIRE(Keep(tool, before));
        CHECK(tool.Unreal(run) == 0);
        CHECK(tool.Out("asset-import-unreal: 0 created, 3 reimported, 0 failed"));
        CHECK(tool.Info(info) == 0 && StringView(tool.captured.out.View()) == before.View());

        // 임시 엔진 디렉터리: 셰이더 없는 프로필과 빈 엔진 필수 목록(저장소 Engine/Saved를 건드리지
        // 않는다). 엔진 플러그인이 없으므로 프로젝트도 플러그인을 켜지 않는다.
        Scene engine(allocator, "ux10a-engine");
        REQUIRE(engine.ready &&
                engine.WriteText("Config/TargetProfiles/ClothGolden.json5", "{}\n") &&
                engine.WriteText("Config/EngineContent.json5", "{\"requiredAssets\": []}\n") &&
                scene.WriteText("Config/CookSettings.json5", "{\"alwaysCook\": [\"/Game/\"]}\n") &&
                scene.WriteText("Scene.rocksproject", PlainProjectDescriptor));
        ClothCook cook;
        tool.assets.engineDirectory = engine.root.Root();
        tool.assets.cookProcessors = {&ClothCook::Register, &cook};
        StringBuilder<64> profile(allocator);
        REQUIRE(profile.TryAppendFormat("--profile={}", CookProfile));
        const StringView cookArgs[] = {profile.View(), scene.project.View()};
        const int32 cooked =
            tool.Call(&commandlet_host::RunAssetCookCommand, &tool.assets, cookArgs);
        if (cooked != 0) {
            tool.Print("asset-cook");
        }

        CHECK(cooked == 0 && tool.Out("published targets 3 cooked 3 reused 0"));
        CHECK(cook.skin.Builds() == ClothMeshLods);
        const StringView load[] = {profile.View(), ClothMeshAsset, scene.project.View()};
        const int32 loaded =
            tool.Call(&commandlet_host::RunAssetLoadCookedCommand, &tool.assets, load);
        if (loaded != 0) {
            tool.Print("asset-load-cooked");
        }

        CHECK(loaded == 0 && tool.Out("packages 3"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_cloth_golden_tests_file
