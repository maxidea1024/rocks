#pragma once

#include "../../Ignis/Tests/IgnisTestMaterials.h"
#include "../../Ignis/Tests/IgnisTestScenes.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

namespace rocks::bake_lighting_test {

using namespace rocks::commandlet_host;
using namespace rocks::ignis_test;

inline constexpr ContextId CornellWorldContext{0x434f524e574f524cull, 1};

// 세션의 패키지를 읽는 빈 편집 World를 연다. session은 world보다 오래 산다.
inline Result<void> OpenSessionWorld(EditSession& session, EditorLevelWorld& world) noexcept {
    EditorLevelWorldDesc desc;
    desc.packages = &session.service->Packages();
    desc.types = &session.types.Types();
    desc.names = &session.types.Names();
    desc.name = "CornellBoxContent";
    desc.context = CornellWorldContext;
    return world.Open(desc);
}

// 에셋의 고정 id다. 저장소의 Sandbox TestContent가 쓰므로 바꾸지 않는다.
inline constexpr uint64 CornellContentHigh = 0x434f524e454c4c00ull;
inline constexpr uint64 CornellContentSeed = 0x434f524e454c4c01ull;
inline constexpr AssetId CornellLevelId{Guid{CornellContentHigh, 1}};
inline constexpr AssetId CornellStationaryLevelId{Guid{CornellContentHigh, 2}};
inline constexpr CornellBoxMaterials CornellContentMaterials{AssetId{Guid{CornellContentHigh, 3}},
                                                             AssetId{Guid{CornellContentHigh, 4}},
                                                             AssetId{Guid{CornellContentHigh, 5}}};

// 6과 7은 굽기 시험의 prefab이 쓴다.
inline constexpr AssetId CornellStreamingLevelId{Guid{CornellContentHigh, 8}};

inline constexpr StringView CornellLevelPath = "/Game/Maps/CornellBox";
inline constexpr StringView CornellStationaryLevelPath = "/Game/Maps/CornellBoxStationary";
inline constexpr StringView CornellStreamingLevelPath = "/Game/Maps/CornellBoxStreaming";
inline constexpr StringView CornellContentMeshPath = "/Game/CornellBox/SM_CornellCube";

// PlayerStart의 역할 번호와 자리다. 90도 시야의 16:9 화면에 열린 앞면이 꽉 차는 거리다.
inline constexpr uint64 CornellStartRole = 0x23;
inline constexpr double CornellStartX = -820.0;

// 스트리밍 레벨의 격자다(Docs/Design/Ignis 14.17.9절). 셀 한 변은 상자를 네 셀로 나누고, 로드
// 범위는 PlayerStart에서 상자 전체를 덮는다.
inline constexpr int32 CornellStreamingCellSize = 300;
inline constexpr int32 CornellStreamingLoadingRange = 1600;

struct CornellContentOptions {
    int32 wallResolution = CornellWallResolution;
    int32 blockResolution = CornellBlockResolution;
    // 0이면 설정의 기본값이다.
    int32 giSamples = 0;
    bool compressLightmaps = true;
};

// Cornell box 레벨 셋과 그 에셋을 열린 프로젝트에 저장한다(Docs/Design/Ignis 14.16.6절). 광원은
// CornellBox가 Static, CornellBoxStationary가 Stationary다. CornellBoxStreaming은 CornellBox와 같고
// 셀로 나눠 스트리밍한다. 이미 있으면 실패한다.
//
// 예:
//   EditSession session(context);
//   REQUIRE(OpenSession(..., /*write=*/true, session, failure));
//   REQUIRE(CornellBoxContent(allocator, session, {}).Save());
class CornellBoxContent {
public:
    CornellBoxContent(Allocator& allocator, EditSession& session,
                      const CornellContentOptions& options) noexcept
        : allocator_(allocator), session_(session), options_(options) {
    }

    Result<void> Save() noexcept {
        if (auto made = SaveAssets(); !made) {
            return made;
        }

        const LevelSource levels[] = {
            {CornellLevelId, CornellLevelPath, ComponentMobility::Static, false},
            {CornellStationaryLevelId, CornellStationaryLevelPath, ComponentMobility::Stationary,
             false},
            {CornellStreamingLevelId, CornellStreamingLevelPath, ComponentMobility::Static, true}};
        for (const LevelSource& source : levels) {
            if (auto saved = SaveLevel(source); !saved) {
                return saved;
            }
        }

        return Result<void>::Success();
    }

private:
    struct LevelSource {
        AssetId id;
        StringView path;
        ComponentMobility lightMobility;
        bool streaming;
    };

    EditorPackageSet& Packages() noexcept {
        return session_.service->Packages();
    }

    Result<void> SaveAssets() noexcept {
        struct MaterialSource {
            AssetId id;
            StringView path;
            LinearColor color;
        };

        const MaterialSource materials[] = {
            {CornellContentMaterials.white, "/Game/CornellBox/M_White", CornellWhite},
            {CornellContentMaterials.red, "/Game/CornellBox/M_Red", CornellRed},
            {CornellContentMaterials.green, "/Game/CornellBox/M_Green", CornellGreen}};
        for (const MaterialSource& source : materials) {
            if (auto made =
                    MakeConstantLitMaterial(Packages(), source.id, source.path, source.color);
                !made) {
                return made;
            }

            if (auto saved = SavePackage(source.id); !saved) {
                return saved;
            }
        }

        BakeTestMeshSpec spec;
        spec.path = CornellContentMeshPath;
        auto mesh = MakeBakeTestMesh(Packages(), CornellContentSeed, spec);
        if (!mesh) {
            return Result<void>::Failure(mesh.Error());
        }

        mesh_ = mesh.Value();
        return SavePackage(mesh_);
    }

    Result<void> SavePackage(AssetId id) noexcept {
        auto saved = Packages().Save(id, session_.lock, EditorSaveOptions{});
        return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    Result<void> SaveLevel(const LevelSource& source) noexcept {
        auto logical = ParseLogicalPath(allocator_, source.path);
        if (!logical) {
            return Result<void>::Failure(logical.Error());
        }

        auto made = NewLevelAsset(allocator_, Packages(), session_.types.Types(), logical.Value(),
                                  source.id);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        EditorLevelWorld world(allocator_);
        if (auto opened = OpenSessionWorld(session_, world); !opened) {
            return opened;
        }

        AssetDiagnostic diagnostic;
        auto level = world.OpenLevel(source.id, true, &diagnostic);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        if (auto built = Build(world.Get(), level.Value().level, source); !built) {
            return built;
        }

        if (auto settled = world.Get().Settle(); !settled) {
            return settled;
        }

        auto saved = rocks::SaveLevel(allocator_, Packages(), session_.lock, world.Get(),
                                      level.Value().level, source.id, &diagnostic);
        return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    Result<void> Build(World& world, ObjectHandle level, const LevelSource& source) noexcept {
        CornellBoxOptions box;
        box.lightMobility = source.lightMobility;
        box.guidSeed = CornellContentSeed;
        auto scene = BuildCornellBox(world, level, mesh_, CornellContentMaterials, box);
        if (!scene) {
            return Result<void>::Failure(scene.Error());
        }

        // 이 World는 메시를 읽지 않는다. 저장이 적는 스트리밍 행의 bounds가 맞게 육면체의 bounds를
        // 넣는다.
        StaticMeshLoadInfo cube(allocator_);
        cube.bounds.boxExtent = Vec3d(0.5, 0.5, 0.5);
        cube.bounds.sphereRadius = cube.bounds.boxExtent.Length();
        cube.materialSlotCount = 1;
        for (usize part = 0; part < CornellPartCount; ++part) {
            const ObjectHandle mesh = scene.Value().meshes[part];
            if (mesh.IsNull()) {
                continue;
            }

            const int32 resolution =
                ignis_test::detail::IsCornellBlock(static_cast<CornellPart>(part))
                    ? options_.blockResolution
                    : options_.wallResolution;
            auto edited = world.With<StaticMeshComponent>(
                mesh, [&](StaticMeshComponent& component) noexcept -> Result<void> {
                    if (auto resized = component.SetOverriddenLightMapRes(resolution); !resized) {
                        return resized;
                    }

                    return component.ApplyLoadedMeshInfo(mesh_, cube);
                });
            if (!edited) {
                return edited;
            }
        }

        SpawnParams start = SpawnParams::At(
            Transform(Quatd::Identity(), Vec3d(CornellStartX, 0.0, 0.0), Vec3d::One()), level);
        start.entityGuid = ignis_test::detail::CornellEntity(CornellStartRole, CornellContentSeed);
        if (auto spawned = world.SpawnActor<PlayerStart>(start); !spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        return world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
            // 기본값으로는 상자에 볼륨 라이트맵의 표본이 축마다 셋뿐이다.
            settings.lightBakeSettings.volumeLightmapDetailCellSize = 50.0f;
            if (options_.giSamples != 0) {
                settings.lightBakeSettings.giSamples = options_.giSamples;
            }

            settings.lightBakeSettings.compressLightmaps = options_.compressLightmaps;
            if (source.streaming) {
                settings.streaming.enabled = true;
                settings.streaming.mainGrid.cellSize = CornellStreamingCellSize;
                settings.streaming.mainGrid.loadingRange = CornellStreamingLoadingRange;
            }
        });
    }

    Allocator& allocator_;
    EditSession& session_;
    CornellContentOptions options_;
    AssetId mesh_{};
};

} // namespace rocks::bake_lighting_test
