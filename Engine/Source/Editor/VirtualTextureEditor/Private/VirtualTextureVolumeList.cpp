// World의 가상 텍스처 볼륨과 이긴 것(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditedVirtualTexture.h"
#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureVolumeList.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/NumericLimits.h>
#include <World/World.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

VirtualTextureVolumeList::VirtualTextureVolumeList() noexcept
    : volumes_(VirtualTextureEditorAllocator()) {
}

Result<void> VirtualTextureVolumeList::Read(World& world, EditorPackageSet& packages) noexcept {
    volumes_.Clear();
    const auto* const scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        return Result<void>::Success();
    }

    for (const ObjectHandle handle : scene->VirtualTextureVolumeComponents()) {
        VirtualTextureVolumeFacts facts;
        facts.component = handle;
        bool isWhole = false;
        auto read = world.With<VirtualTextureVolumeComponent>(
            handle, [&](VirtualTextureVolumeComponent& component) noexcept {
                facts.texture = component.VirtualTexture().asset;
                facts.world = Transform(component.WorldQuaternion(), component.WorldLocation(),
                                        component.WorldScale3D());
                facts.needsPolyte = component.IsEnabledForPolyteOnly();
                facts.hidesPrimitives = component.HidesPrimitives();
                // 하위 객체를 가리키는 참조는 장면이 받지 않는다.
                isWhole = component.VirtualTexture().objectPath.ByteCount() == 0;
                if (component.SceneOrder() == 0 || component.SceneTexture() != facts.texture) {
                    // 장면의 값은 아직 앞 에셋의 것이다.
                    facts.order = NumericLimits<uint64>::Max();
                    return;
                }

                facts.order = component.SceneOrder();
                if (component.LoadedValues()) {
                    facts.isLoaded = true;
                    facts.content = component.LoadedValues()->content;
                }
            });
        if (!read) {
            return read;
        }

        const Vec3d& scale = facts.world.scale;
        facts.isUsable = !facts.texture.IsNull() && isWhole && facts.world.IsValid() &&
                         scale.x > 0.0 && scale.y > 0.0 && scale.z > 0.0;
        if (auto pushed = volumes_.TryPushBack(facts); !pushed) {
            return pushed;
        }
    }

    // 볼륨이 아직 읽지 않은 에셋은 열린 패키지에서만 읽는다. 상태를 보려고 파일을 열지 않는다.
    for (VirtualTextureVolumeFacts& facts : volumes_) {
        if (facts.content || facts.texture.IsNull() || packages.Find(facts.texture) == nullptr) {
            continue;
        }

        if (const auto values = ReadEditedVirtualTexture(packages, facts.texture)) {
            facts.content = values.Value().content;
        }
    }

    return Result<void>::Success();
}

const VirtualTextureVolumeFacts*
VirtualTextureVolumeList::Find(ObjectHandle component) const noexcept {
    for (const VirtualTextureVolumeFacts& facts : volumes_) {
        if (facts.component == component) {
            return &facts;
        }
    }

    return nullptr;
}

const VirtualTextureVolumeFacts*
VirtualTextureVolumeList::FindUsed(AssetId texture) const noexcept {
    const VirtualTextureVolumeFacts* found = nullptr;
    for (const VirtualTextureVolumeFacts& facts : volumes_) {
        if (facts.texture == texture && facts.isUsable && facts.isLoaded && !facts.needsPolyte &&
            (found == nullptr || facts.order > found->order)) {
            found = &facts;
        }
    }

    return found;
}

bool VirtualTextureVolumeList::Contains(AssetId texture) const noexcept {
    for (const VirtualTextureVolumeFacts& facts : volumes_) {
        if (facts.texture == texture) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
