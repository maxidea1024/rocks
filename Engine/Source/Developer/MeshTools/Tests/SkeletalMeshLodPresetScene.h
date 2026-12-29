#pragma once

#include "SkeletalMeshReductionScene.h"

#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>

// LOD 설정 에셋 시험이 함께 쓰는 자리다(Docs/Design/MeshAnimationAssets 6.9절): 스킨 메시 장면에
// LOD 설정 에셋 패키지 하나를 더하고 메시가 그것을 가리키게 한다.
//
// 사용 예:
//   CookScene scene;
//   REQUIRE(scene.ready && MakeReduced(scene, 1));
//   LodSettingsAsset settings(scene);
//   REQUIRE(settings.ready && settings.Assign());
//   REQUIRE(settings.Edit([](SkeletalMeshLodSettings& value) noexcept { ... return true; }));
namespace rocks::test::skeletal_mesh_lod_preset_test {

using rocks::test::skeletal_mesh_cook_test::CookScene;
using rocks::test::skeletal_mesh_cook_test::MeshId;

inline constexpr uint64 LodSettingsSeed = 0xc001;

// preset 하나를 더하고 fill(preset)로 채운다.
template <class Fn>
bool AddPreset(SkeletalMeshLodSettings& settings, Fn&& fill) noexcept {
    SkeletalMeshLodPreset preset(settings.lods.GetAllocator());
    return fill(preset) && settings.lods.TryPushBack(Move(preset)).IsOk();
}

// 줄이지 않는 LOD 0의 preset이다.
inline bool AddFullPreset(SkeletalMeshLodSettings& settings) noexcept {
    return AddPreset(settings, [](SkeletalMeshLodPreset& preset) noexcept {
        preset.screenSize.defaultValue = 1.0f;
        preset.reduction.percentTriangles = 1.0f;
        preset.reduction.percentVertices = 1.0f;
        return true;
    });
}

// LOD 설정 에셋 패키지다. scene보다 먼저 사라져야 한다(뒤에 선언한다).
struct LodSettingsAsset {
    explicit LodSettingsAsset(CookScene& owner) noexcept : scene(owner) {
        auto made = NewPackage(*scene.editor, scene.EditorAccess(), MeshId(LodSettingsSeed),
                               PackageKind::Editor);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        auto created = scene.editor->NewObject<SkeletalMeshLodSettings>(
            scene.EditorAccess(), TypeIdOf<SkeletalMeshLodSettings>(), package.Handle(), "");
        if (created) {
            settings = created.Value().Handle();
            ready = true;
        }
    }

    // 메시가 이 에셋을 쓰게 한다. 값은 옮기지 않는다.
    bool Assign() noexcept {
        return scene.Edit([&](SkeletalMesh& mesh) noexcept {
            return scene.editor
                ->SetReference(scene.EditorAccess(), scene.mesh, mesh.lodSettings, settings)
                .IsOk();
        });
    }

    template <class Fn>
    bool Edit(Fn&& fn) noexcept {
        auto borrowed =
            scene.editor->ResolveForWrite<SkeletalMeshLodSettings>(scene.EditorAccess(), settings);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    CookScene& scene;
    RootRef<Package> package;
    ObjectHandle settings{};
    bool ready = false;
};

} // namespace rocks::test::skeletal_mesh_lod_preset_test
