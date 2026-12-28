#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureDetails.h"

#include "VirtualTextureEditorAllocator.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>

namespace rocks::editor {

namespace {

constexpr StringView TextureDetailsOwner("VirtualTextureEditorTexture");
// 물체와 지형이 그릴 가상 텍스처의 목록이다. 두 클래스에서 이름이 같다.
constexpr StringView VirtualTexturesField("virtualTextures");

} // namespace

Result<void>
VirtualTextureDetails::Register(InspectorClassLayouts& layouts,
                                VirtualTextureInfoRows::FindDevice&& findDevice) noexcept {
    Unregister();
    auto shared = SharedPtr<VirtualTextureInfoRows::FindDevice>::TryMake(
        VirtualTextureEditorAllocator(), Move(findDevice));
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    findDevice_ = Move(shared.Value());
    layouts_ = &layouts;
    auto added = layouts.Register(
        GeneratedType<RuntimeVirtualTexture>::Id(), TextureDetailsOwner,
        InspectorClassLayoutCall::CreateRaw(this, &VirtualTextureDetails::LayoutTexture));
    for (const TypeId user :
         {GeneratedType<PrimitiveComponent>::Id(), GeneratedType<TerrainProxy>::Id()}) {
        added =
            added ? layouts.Register(user, TextureDetailsOwner, &VirtualTextureDetails::LayoutUser)
                  : Move(added);
    }

    if (!added) {
        Unregister();
    }

    return added;
}

void VirtualTextureDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(TextureDetailsOwner);
        layouts_ = nullptr;
    }

    findDevice_.Reset();
}

Result<void> VirtualTextureDetails::LayoutTexture(InspectorLayoutBuilder& layout) noexcept {
    // 여럿을 고르면 값이 서로 달라 보일 것이 없다(UE와 같다).
    if (layout.Targets().Size() != 1) {
        return Result<void>::Success();
    }

    auto rows = SharedPtr<VirtualTextureInfoRows>::TryMake(VirtualTextureEditorAllocator(), layout,
                                                           findDevice_);
    return rows ? rows.Value()->Add(layout) : Result<void>::Failure(rows.Error());
}

Result<void> VirtualTextureDetails::LayoutUser(InspectorLayoutBuilder& layout) noexcept {
    return layout.RestrictFieldAsset(VirtualTexturesField,
                                     GeneratedType<RuntimeVirtualTexture>::Id());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
