#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RuntimeVirtualTextureValues.h>

namespace rocks::editor {

// World의 볼륨 하나에서 읽은 값이다(VirtualTextureVolumeList).
struct VirtualTextureVolumeFacts {
    ObjectHandle component;
    AssetId texture;
    // 볼륨의 [0, 1]³ 상자 → 세계다.
    Transform world;
    // VirtualTextureVolumeComponent::SceneOrder다. 방금 넣거나 바꾼 에셋의 차례는 다음 프레임에
    // 정해지고 가장 늦은 것이 되므로, 그때까지는 가장 큰 수다.
    uint64 order = 0;
    // 장면이 쓸 수 있는 변환과 에셋인지다. 실제로 쓰는지는 VirtualTextureVolumeList가 안다.
    bool isUsable = false;
    // 장면이 에셋을 읽어 볼륨을 넣었는지다. 읽는 중이거나 읽지 못했으면 거짓이다.
    bool isLoaded = false;
    // 장면이 Polyte를 그릴 수 있을 때만 쓰는 볼륨인지다.
    bool needsPolyte = false;
    bool hidesPrimitives = false;
    // 담는 것이다. 에셋을 아직 읽지 않아 모르면 비어 있다.
    Optional<VirtualTextureContent> content;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
