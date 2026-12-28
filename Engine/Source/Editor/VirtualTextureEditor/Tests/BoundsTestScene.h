#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <TestSupport/Test.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <VirtualTextureTypes/VirtualTextureTypes.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Editor/BoundsCopyComponent.generated.h>
#include <World/Editor/BoundsCopyComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

#include "../../TerrainEditor/Tests/TerrainEditorServiceTestSupport.h"
#include "../Private/VirtualTextureEditorAllocator.h"

// 열린 레벨에 상자, 볼륨, 지형을 놓는 장면이다(Docs/Design/VirtualTexture 9.1.1절). 범위를 옮기는
// 시험들이 함께 쓴다.
namespace rocks::editor::bounds_test {

using namespace rocks::test::terrain_editor;
using service_support::AssetEnv;
using service_support::ServiceTerrainScene;
using Volume = VirtualTextureVolumeComponent;

// 볼륨의 가상 텍스처와, 아무 볼륨도 쓰지 않는 것이다.
inline constexpr AssetId GroundTexture{Guid{0x626f756e64737674ull, 1}};
inline constexpr AssetId OtherTexture{Guid{0x626f756e64737674ull, 2}};
inline constexpr StringView GroundTexturePath = "/Game/Terrain/RVT_Ground";
inline constexpr StringView OtherTexturePath = "/Game/Terrain/RVT_Other";
// 상자의 회전을 푼 값의 반올림 오차(cm)다.
inline constexpr double BoundsError = 1.0e-6;

inline bool IsNear(const Vec3d& left, const Vec3d& right, double error = BoundsError) noexcept {
    return math::Abs(left.x - right.x) <= error && math::Abs(left.y - right.y) <= error &&
           math::Abs(left.z - right.z) <= error;
}

// 두 회전이 같은지다. q와 -q는 같은 회전이다.
inline bool IsSameRotation(const Quatd& left, const Quatd& right) noexcept {
    return IsNear(left.RotateVector(Vec3d::UnitX()), right.RotateVector(Vec3d::UnitX())) &&
           IsNear(left.RotateVector(Vec3d::UnitZ()), right.RotateVector(Vec3d::UnitZ()));
}

inline Quatd Yaw(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::Up(), math::DegreesToRadians(degrees));
}

inline bool RegisterBoundsTypes(ModuleRegistration& modules) noexcept {
    return service_support::ServiceRegisterTerrainTypes(modules) &&
           RegisterVirtualTextureTypes(modules).IsOk();
}

struct BoundsScene {
    explicit BoundsScene(AssetEnv& env) noexcept : setup(env) {
        setup.level.extraTypes = &RegisterBoundsTypes;
        ready = env.Ready() && setup.catalog.AddRenderScene() && setup.Start(env, false) &&
                setup.OpenLevel();
    }

    World& GetWorld() noexcept {
        return setup.GetWorld();
    }

    TransactionHistory& History() noexcept {
        return setup.History();
    }

    ObjectHandle Level() noexcept {
        return setup.level.levels->Level();
    }

    // root가 T인 Actor를 at에 놓는다. 돌려주는 것은 root다.
    template <typename T>
    ObjectHandle Add(const Transform& at) noexcept {
        auto scope = History().BeginUnrecorded();
        SpawnParams params;
        params.level = Level();
        World& world = GetWorld();
        auto actor = world.SpawnActor<Actor>(params);
        auto added = scope && actor ? world.AddComponent<T>(actor.Value())
                                    : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
        if (!added) {
            return {};
        }

        const bool isPlaced = world
                                  .With<Actor>(actor.Value(),
                                               [&](Actor& value) noexcept {
                                                   return value.SetRootComponent(added.Value());
                                               })
                                  .IsOk() &&
                              world
                                  .With<SceneComponent>(added.Value(),
                                                        [&](SceneComponent& scene) noexcept {
                                                            return scene.SetRelativeTransform(at);
                                                        })
                                  .IsOk();
        return isPlaced ? added.Value() : ObjectHandle{};
    }

    // 반 크기가 extent인 상자다. texture가 비어 있지 않으면 그 가상 텍스처에 그린다.
    ObjectHandle AddBox(const Vec3d& location, const Vec3d& extent, AssetId texture = {},
                        const Quatd& rotation = Quatd::Identity()) noexcept {
        const ObjectHandle box = Add<BoxComponent>(Transform(rotation, location, Vec3d::One()));
        auto set = GetWorld().With<BoxComponent>(
            box, [&](BoxComponent& component) noexcept -> Result<void> {
                Array<SoftObjectRef<Object>> textures(VirtualTextureEditorAllocator());
                SoftObjectRef<Object> held(VirtualTextureEditorAllocator());
                if (!texture.IsNull() &&
                    (!held.TryAssign(texture, StringView()) || !textures.TryPushBack(Move(held)))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                auto sized = component.SetBoxExtent(extent);
                return sized ? component.SetVirtualTextures(textures.View()) : Move(sized);
            });
        return set ? box : ObjectHandle{};
    }

    ObjectHandle AddVolume(const Transform& at, AssetId texture = GroundTexture) noexcept {
        const ObjectHandle volume = Add<Volume>(at);
        auto set = GetWorld().With<Volume>(volume, [&](Volume& component) noexcept -> Result<void> {
            SoftObjectRef<RuntimeVirtualTexture> held(VirtualTextureEditorAllocator());
            if (!texture.IsNull()) {
                if (auto assigned = held.TryAssign(texture, StringView()); !assigned) {
                    return assigned;
                }
            }

            return component.SetVirtualTexture(held);
        });
        return set ? volume : ObjectHandle{};
    }

    // 볼륨이 object의 Actor에 맞추게 한다.
    bool Align(ObjectHandle volume, ObjectHandle object) noexcept {
        World& world = GetWorld();
        auto ref = world.MakeEntityRef(VirtualTextureEditorAllocator(),
                                       world.GetOwningActor(object), Level());
        return ref && world
                          .With<Volume>(volume,
                                        [&](Volume& component) noexcept {
                                            return component.SetBoundsAlignActor(ref.Value());
                                        })
                          .IsOk();
    }

    // component의 Actor에 BoundsCopyComponent를 붙인다. source가 null이면 가리키는 것이 없다.
    ObjectHandle AddCopy(ObjectHandle component, ObjectHandle source) noexcept {
        auto scope = History().BeginUnrecorded();
        World& world = GetWorld();
        auto added = world.AddComponent<BoundsCopyComponent>(world.GetOwningActor(component));
        if (!scope || !added) {
            return {};
        }

        if (source.IsNull()) {
            return added.Value();
        }

        auto ref = world.MakeEntityRef(VirtualTextureEditorAllocator(),
                                       world.GetOwningActor(source), Level());
        const bool isSet = ref && world
                                      .With<BoundsCopyComponent>(
                                          added.Value(),
                                          [&](BoundsCopyComponent& copy) noexcept {
                                              return copy.boundsSourceActor.Assign(ref.Value());
                                          })
                                      .IsOk();
        return isSet ? added.Value() : ObjectHandle{};
    }

    // component의 상대 변환을 바꾼다. 기록하지 않는다.
    bool Place(ObjectHandle component, const Transform& at) noexcept {
        auto scope = History().BeginUnrecorded();
        return scope && GetWorld()
                            .With<SceneComponent>(component,
                                                  [&](SceneComponent& scene) noexcept {
                                                      return scene.SetRelativeTransform(at);
                                                  })
                            .IsOk();
    }

    bool PlaceActor(ObjectHandle actor, const Transform& at) noexcept {
        ObjectHandle root;
        return GetWorld()
                   .With<Actor>(actor, [&](Actor& value) noexcept { root = value.RootComponent(); })
                   .IsOk() &&
               Place(root, at);
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        auto scope = History().BeginUnrecorded();
        return scope && GetWorld()
                            .With<SceneComponent>(child,
                                                  [&](SceneComponent& component) noexcept {
                                                      return component.AttachTo(parent);
                                                  })
                            .IsOk();
    }

    // component의 월드 변환이다. 기울어졌으면 시험 실패다.
    Transform WorldOf(ObjectHandle component) noexcept {
        // 실행 취소가 되돌린 값은 프레임 끝에 월드 변환에 반영된다.
        GetWorld().FlushDeferredEditEffects();
        Transform found;
        auto read = GetWorld().With<SceneComponent>(component, [&](SceneComponent& at) noexcept {
            found = Transform(at.WorldQuaternion(), at.WorldLocation(), at.WorldScale3D());
        });
        CHECK(read);
        return found;
    }

    // proxy의 가상 텍스처 목록 끝에 texture를 넣는다. null이면 빈 칸이다.
    bool ListTexture(ObjectHandle proxy, AssetId texture) noexcept {
        SoftObjectRef<Object> held(VirtualTextureEditorAllocator());
        return (texture.IsNull() || held.TryAssign(texture, StringView()).IsOk()) &&
               GetWorld()
                   .With<TerrainProxy>(proxy,
                                       [&](TerrainProxy& found) noexcept {
                                           return found.virtualTextures.TryPushBack(Move(held));
                                       })
                   .IsOk();
    }

    // 지형 하나(component 하나)를 놓고 그 가상 텍스처 목록에 texture를 넣는다.
    bool AddTerrain(AssetId texture) noexcept {
        auto scope = History().BeginUnrecorded();
        return scope && setup.SpawnTerrain(false) && GiveTerrainBox(setup.spawned.component) &&
               (texture.IsNull() || ListTexture(setup.spawned.owner, texture));
    }

    // 지형의 X쪽 옆에 region(component 하나)을 놓는다.
    bool AddRegion(ObjectHandle& region, ObjectHandle& component) noexcept {
        auto scope = History().BeginUnrecorded();
        return scope && setup.SpawnRegion(region, component) && GiveTerrainBox(component);
    }

    // 병합이 채우는 component의 상자를 넣는다. 병합하지 않은 지형은 크기가 없다.
    bool GiveTerrainBox(ObjectHandle component) noexcept {
        return GetWorld()
            .With<TerrainComponent>(component,
                                    [](TerrainComponent& part) noexcept -> Result<void> {
                                        part.cachedLocalBox = Box<double>(
                                            Vec3d(0.0, 0.0, -1.0), Vec3d(OpsQuads, OpsQuads, 1.0));
                                        // 자리를 옮겼다 되돌려, 계산해 둔 경계를 버린다.
                                        const Transform place = part.RelativeTransform();
                                        Transform moved = place;
                                        moved.translation.x += 1.0;
                                        auto done = part.SetRelativeTransform(moved);
                                        return done ? part.SetRelativeTransform(place) : Move(done);
                                    })
            .IsOk();
    }

    // 가상 텍스처 패키지를 만든다. 저장하지 않는다.
    bool MakeTexture(
        AssetId id, StringView text, uint32 tileCountLog2, VirtualTextureTileSize tileSize,
        VirtualTextureContent content = VirtualTextureContent::BaseColorNormalSpecular) noexcept {
        EditorPackageSet& packages = setup.Packages();
        auto path = ParseLogicalPath(VirtualTextureEditorAllocator(), text);
        {
            auto scope = setup.level.base.session.BeginWrite();
            if (!path || !scope ||
                !packages.Create(path.Value(), GeneratedType<RuntimeVirtualTexture>::Id(), id)) {
                return false;
            }
        }

        auto asset = setup.Representative(id);
        if (!asset) {
            return false;
        }

        auto writable = packages.Registry().ResolveForWrite<RuntimeVirtualTexture>(
            packages.Access(), asset.Value());
        if (!writable) {
            return false;
        }

        auto texture = writable.Value().Get();
        if (!texture) {
            return false;
        }

        texture.Value()->tileCountLog2 = tileCountLog2;
        texture.Value()->tileSize = tileSize;
        texture.Value()->content = content;
        return true;
    }

    ServiceTerrainScene setup;
    bool ready = false;
};

} // namespace rocks::editor::bounds_test

#endif // ROCKS_WITH_EDITOR_DATA
