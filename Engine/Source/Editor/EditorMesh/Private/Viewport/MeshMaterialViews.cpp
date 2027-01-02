#include "MeshMaterialViews.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "../MeshEditorAssets.h"
#include "MaterialMaskImage.h"
#include "MeshMaterialMasks.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <RenderData/RenderTerrainDesc.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 미리보기 메시의 머티리얼을 바꾸는 보기다(Docs/Design/MeshEditor 21.3절 3–5).
namespace rocks::editor {

namespace mesh_material_views_file {

namespace {

// M_MaterialMaskView의 파라미터 이름이다(Engine/SourceArt/Editor/Mesh/make_mesh_editor.py).
constexpr StringView MaskTextureParameter = "MaskTexture";
constexpr StringView MaskSizeParameter = "MaskSize";
constexpr StringView AddressModesParameter = "AddressModes";
constexpr StringView UvWeightsAParameter = "UvWeightsA";
constexpr StringView UvWeightsBParameter = "UvWeightsB";
constexpr uint32 UvWeightCount = 4;

uint64 ConnectionOf(const World& world) noexcept {
    const RenderTerrainScene* const scene = world.GetRenderTerrainScene();
    return scene != nullptr ? scene->ConnectionSerial() : 0;
}

// first부터 네 채널 가운데 channel의 자리만 1이다.
LinearColor UvWeights(uint32 channel, uint32 first) noexcept {
    const auto weight = [channel, first](uint32 index) noexcept {
        return channel == first + index ? 1.0f : 0.0f;
    };
    return LinearColor(weight(0), weight(1), weight(2), weight(3));
}

Result<void> SetMaskValues(RenderMaterialScene& scene, NamePool& names, RuntimeMaterialId material,
                           const MaterialMaskData& mask, SlotHandle texture) noexcept {
    struct VectorValue {
        StringView name;
        LinearColor value;
    };

    const VectorValue vectors[] = {
        {MaskSizeParameter,
         LinearColor(static_cast<float>(mask.width), static_cast<float>(mask.height), 0.0f, 0.0f)},
        {AddressModesParameter, LinearColor(static_cast<float>(mask.addressX),
                                            static_cast<float>(mask.addressY), 0.0f, 0.0f)},
        {UvWeightsAParameter, UvWeights(mask.uvChannel, 0)},
        {UvWeightsBParameter, UvWeights(mask.uvChannel, UvWeightCount)}};
    for (const VectorValue& vector : vectors) {
        auto name = names.TryIntern(vector.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto set = scene.SetVector(material, name.Value(), vector.value); !set) {
            return set;
        }
    }

    auto name = names.TryIntern(MaskTextureParameter);
    return name ? scene.SetInsertedTexture(material, name.Value(), texture)
                : Result<void>::Failure(name.Error());
}

// 바꿀 수 있는 슬롯 수다. 나머지가 있으면 알린다.
usize ReachableSlots(usize slots) noexcept {
    const usize count = math::Min(slots, static_cast<usize>(ComponentMaterialSlotCount));
    if (count < slots) {
        Log::Warning(LogEditorMesh,
                     "Only the first {Count} of {Slots} material slots show the material view",
                     count, slots);
    }

    return count;
}

} // namespace

} // namespace mesh_material_views_file

using namespace mesh_material_views_file;

bool MeshMaterialViews::Update(World& world, const MeshMaterialTarget& target,
                               MeshMaterialView view, const ReadMasks& readMasks) noexcept {
    const uint64 connection = view == MeshMaterialView::Masks ? ConnectionOf(world) : 0;
    const bool ready =
        !target.mesh.IsNull() && (view != MeshMaterialView::Masks || connection != 0);
    const bool isCurrent = view == shown_ && (view == MeshMaterialView::None || !ready ||
                                              (target.mesh == mesh_ && connection == connection_));
    if (isCurrent || (!ready && shown_ == MeshMaterialView::None)) {
        return false;
    }

    // 새 머티리얼을 건 뒤에 앞의 텍스처를 놓는다. 연결이 바뀌었으면 텍스처는 이미 사라졌다.
    RenderTerrainScene* const scene = world.GetRenderTerrainScene();
    const bool ownsTextures = scene != nullptr && scene->ConnectionSerial() == connection_;
    const Array<SlotHandle> old = Move(textures_);
    textures_ = Array<SlotHandle>(allocator_);

    // 기다리는 동안에는 앞 보기를 남기지 않는다.
    shown_ = ready ? view : MeshMaterialView::None;
    mesh_ = ready ? target.mesh : ObjectHandle{};
    connection_ = connection;
    Result<void> shown = Result<void>::Success();
    if (shown_ == MeshMaterialView::VertexColors) {
        shown = ShowVertexColors(world, target.component, ReachableSlots(target.slots));
    } else if (shown_ == MeshMaterialView::Masks) {
        shown = ShowMasks(world, target.component, ReachableSlots(target.slots), readMasks);
    }

    if (!shown) {
        Log::Warning(LogEditorMesh, "The material view could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    if (!shown || shown_ == MeshMaterialView::None) {
        if (const auto restored = Restore(world, target.component); !restored) {
            Log::Warning(LogEditorMesh, "The mesh materials could not be restored ({Error})",
                         ErrorCodeName(restored.Error()));
        }
    }

    for (const SlotHandle texture : old) {
        if (ownsTextures) {
            scene->RemoveTexture(texture);
        }
    }

    return true;
}

Result<void> MeshMaterialViews::ShowVertexColors(World& world, ObjectHandle component,
                                                 usize slots) const noexcept {
    SoftObjectRef<MaterialBase> material(allocator_);
    material.asset = EngineVertexColorMaterialId;
    return world.With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& mesh) noexcept -> Result<void> {
            // 앞 메시에 슬롯이 더 많았을 수 있다.
            if (auto removed = mesh.TruncateOverrideMaterials(slots); !removed) {
                return removed;
            }

            for (usize slot = 0; slot < slots; ++slot) {
                if (auto set = mesh.SetMaterial(static_cast<int32>(slot), material); !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        });
}

Result<void> MeshMaterialViews::ShowMasks(World& world, ObjectHandle component, usize slots,
                                          const ReadMasks& readMasks) noexcept {
    RenderMaterialScene* const materials = world.GetRenderMaterialScene();
    RenderTerrainScene* const scene = world.GetRenderTerrainScene();
    NamePool* const names = world.Objects().Names();
    if (materials == nullptr || scene == nullptr || names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    MeshMaterialMasks masks(allocator_);
    if (auto read = readMasks.Execute(masks); !read) {
        return read;
    }

    Array<RuntimeMaterialId> made(allocator_);
    Result<void> result = made.TryReserve(masks.masks.Size());
    if (result) {
        result = textures_.TryReserve(masks.masks.Size());
    }

    for (usize index = 0; index < masks.masks.Size() && result; ++index) {
        const MaterialMaskData& mask = *masks.masks[index];
        Array<uint8> pixels(allocator_);
        result = MakeMaterialMaskImage(mask, pixels);
        if (!result) {
            break;
        }

        auto texture =
            scene->AddTexture({.width = mask.width, .height = mask.height}, pixels.View());
        if (!texture) {
            result = Result<void>::Failure(texture.Error());
            break;
        }

        result = textures_.TryPushBack(texture.Value());
        auto material = materials->CreateRuntimeMaterial(MaterialMaskViewId);
        if (!material) {
            result = Result<void>::Failure(material.Error());
            break;
        }

        result = made.TryPushBack(material.Value());
        if (result) {
            result = SetMaskValues(*materials, *names, material.Value(), mask, texture.Value());
        }
    }

    if (result) {
        result = world.With<StaticMeshComponent>(
            component, [&](StaticMeshComponent& mesh) noexcept -> Result<void> {
                // 마스크가 없는 슬롯은 제 머티리얼로 그린다.
                if (auto removed = mesh.TruncateOverrideMaterials(0); !removed) {
                    return removed;
                }

                for (const MeshMaskSlot& use : masks.slots) {
                    if (use.slot >= slots) {
                        continue;
                    }

                    auto set =
                        mesh.SetRuntimeMaterial(static_cast<int32>(use.slot), made[use.mask]);
                    if (!set) {
                        return set;
                    }
                }

                return Result<void>::Success();
            });
    }

    // 슬롯이 저마다 사용자를 잡았다.
    for (const RuntimeMaterialId material : made) {
        materials->ReleaseRuntimeMaterial(material);
    }

    return result;
}

Result<void> MeshMaterialViews::Restore(World& world, ObjectHandle component) const noexcept {
    return world.With<StaticMeshComponent>(component, [](StaticMeshComponent& mesh) noexcept {
        return mesh.TruncateOverrideMaterials(0);
    });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
