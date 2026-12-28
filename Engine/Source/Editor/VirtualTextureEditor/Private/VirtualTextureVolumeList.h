#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureVolumeFacts.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::editor {

// World에 등록된 가상 텍스처 볼륨들과, 에셋마다 어느 것이 쓰이는지다(Docs/Design/VirtualTexture
// 9.1.3절). 읽은 때의 값이다.
//
// 사용 예:
//   VirtualTextureVolumeList volumes;
//   if (auto read = volumes.Read(world, packages); !read) { return read; }
//   const VirtualTextureVolumeFacts* const used = volumes.FindUsed(texture);
//   for (const VirtualTextureVolumeFacts& volume : volumes.All()) {
//       if (volume.texture == texture && VirtualTextureVolumeList::MayBeUsed(volume, used)) { ... }
//   }
class VirtualTextureVolumeList {
public:
    VirtualTextureVolumeList() noexcept;

    // 다시 읽는다. World 객체를 빌리지 않은 자리에서 부른다. 오류: 볼륨을 읽지 못함, 할당 실패.
    Result<void> Read(World& world, EditorPackageSet& packages) noexcept;

    // component의 값이다. 등록된 볼륨이 아니면 null이다. 아래와 함께 다음 Read까지 유효하다.
    const VirtualTextureVolumeFacts* Find(ObjectHandle component) const noexcept;
    Span<const VirtualTextureVolumeFacts> All() const noexcept {
        return volumes_.View();
    }

    // 쓸 수 있다고 확실히 아는 texture의 볼륨 가운데 가장 늦은 것이다. 없으면 null이다. 렌더러가
    // 쓰는 것은 이것이거나, 이보다 늦지만 확실하지 않은 것(에셋을 읽는 중이거나 Polyte가
    // 필요함)이다.
    const VirtualTextureVolumeFacts* FindUsed(AssetId texture) const noexcept;
    // used가 volume.texture의 FindUsed일 때, 렌더러가 volume을 쓸 수도 있는지다.
    static bool MayBeUsed(const VirtualTextureVolumeFacts& volume,
                          const VirtualTextureVolumeFacts* used) noexcept {
        return volume.isUsable && (used == nullptr || volume.order >= used->order);
    }
    // texture를 가리키는 볼륨이 있는지다. 쓸 수 없는 볼륨도 센다.
    bool Contains(AssetId texture) const noexcept;

private:
    Array<VirtualTextureVolumeFacts> volumes_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
