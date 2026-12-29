#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

namespace rocks {

// 런타임 가상 텍스처의 범위를 놓는 Actor다(Docs/Design/VirtualTexture 5.2절, UE
// ARuntimeVirtualTextureVolume). root가 VirtualTextureVolumeComponent다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLDINTEGRATION_API VirtualTextureVolume : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // 셀로 나뉘면 셀이 오갈 때마다 가상 텍스처를 새로 만든다. 그래서 늘 읽는다.
    explicit VirtualTextureVolume(Allocator& allocator) noexcept : Actor(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 선언 root VirtualTextureVolumeComponent다. 파괴되면 null이다.
    ObjectHandle VirtualTextureVolumeComponentHandle() const noexcept {
        return virtualTextureVolumeComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root)
    ObjectRef<VirtualTextureVolumeComponent> virtualTextureVolumeComponent;
};

} // namespace rocks
