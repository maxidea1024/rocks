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

inline constexpr StringView CornellLevelPath = "/Game/Maps/CornellBox";
inline constexpr StringView CornellStationaryLevelPath = "/Game/Maps/CornellBoxStationary";
inline constexpr StringView CornellContentMeshPath = "/Game/CornellBox/SM_CornellCube";

// PlayerStart의 역할 번호와 자리다. 90도 시야의 16:9 화면에 열린 앞면이 꽉 차는 거리다.
inline constexpr uint64 CornellStartRole = 0x23;
inline constexpr double CornellStartX = -820.0;

struct CornellContentOptions {
    int32 wallResolution = CornellWallResolution;
    int32 blockResolution = CornellBlockResolution;
    // 0이면 설정의 기본값이다.
    int32 giSamples = 0;
    bool compressLightmaps = true;
};

// Cornell box 레벨 둘과 그 에셋을 열린 프로젝트에 저장한다(Docs/Design/Ignis 14.16.6절). 광원은
// CornellBox가 Static, CornellBoxStationary가 Stationary다. 이미 있으면 실패한다.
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

        if (auto saved = SaveLevel(CornellLevelPath, CornellLevelId, ComponentMobility::Static);
            !saved) {
            return saved;
        }

        return SaveLevel(CornellStationaryLevelPath, CornellStationaryLevelId,
                         ComponentMobility::Stationary);
    }

private:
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

    Result<void> SaveLevel(StringView path, AssetId id, ComponentMobility lightMobility) noexcept {
        auto logical = ParseLogicalPath(allocator_, path);
        if (!logical) {
            return Result<void>::Failure(logical.Error());
        }

        auto made =
            NewLevelAsset(allocator_, Packages(), session_.types.Types(), logical.Value(), id);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        EditorLevelWorld world(allocator_);
        if (auto opened = OpenSessionWorld(session_, world); !opened) {
            return opened;
        }

        AssetDiagnostic diagnostic;
        auto level = world.OpenLevel(id, true, &diagnostic);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        if (auto built = Build(world.Get(), level.Value().level, lightMobility); !built) {
            return built;
        }

        if (auto settled = world.Get().Settle(); !settled) {
            return settled;
        }

        auto saved = rocks::SaveLevel(allocator_, Packages(), session_.lock, world.Get(),
                                      level.Value().level, id, &diagnostic);
        return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    Result<void> Build(World& world, ObjectHandle level, ComponentMobility lightMobility) noexcept {
        CornellBoxOptions box;
        box.lightMobility = lightMobility;
        box.guidSeed = CornellContentSeed;
        auto scene = BuildCornellBox(world, level, mesh_, CornellContentMaterials, box);
        if (!scene) {
            return Result<void>::Failure(scene.Error());
        }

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
                mesh, [resolution](StaticMeshComponent& component) noexcept {
                    return component.SetOverriddenLightMapRes(resolution);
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

        return world.WithWorldSettings<WorldSettings>([this](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.giSamples = options_.giSamples;
            settings.lightBakeSettings.compressLightmaps = options_.compressLightmaps;
        });
    }

    Allocator& allocator_;
    EditSession& session_;
    CornellContentOptions options_;
    AssetId mesh_{};
};

} // namespace rocks::bake_lighting_test
