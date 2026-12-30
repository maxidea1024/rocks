#pragma once

#include "MaterialNodeTextureAccess.h"

#include <Core/Containers/Array.h>

namespace rocks::editor {

// 창 하나의 노드 그림이 쓰는 텍스처다. 같은 텍스처를 쓰는 그림은 UI 텍스처 하나를 나눠 쓴다.
//
// 텍스처가 새 판으로 바뀌거나 더 큰 mip이 올라오면 Update가 새 id로 다시 잇고 참을 돌려준다.
// 보이던 텍스처를 더는 그릴 수 없으면(CPU 전용으로 다시 저장) id를 비우고 Failed로 둔 뒤 참을
// 돌려준다. 앞 id를 쓰는 브러시를 모두 새로 만든 뒤 ReleaseRetired로 앞 것을 놓는다.
//
// 사용 예:
//   (void)textures.Hold(id);
//   if (textures.Update()) { ... 브러시를 다시 만든다 ... }     // 프레임마다
//   if (textures.StateOf(id) == MaterialNodeTextureState::Ready) { Use(textures.Find(id)); }
//   textures.Drop(id);
//   textures.ReleaseRetired();
//
// 스레드: UI 스레드 전용이다.
class MaterialNodeTextures final {
public:
    MaterialNodeTextures(Allocator& allocator,
                         SharedPtr<MaterialNodeTextureAccess> access) noexcept;
    ~MaterialNodeTextures() noexcept;

    MaterialNodeTextures(const MaterialNodeTextures&) = delete;
    MaterialNodeTextures& operator=(const MaterialNodeTextures&) = delete;

    // texture를 쓴다. 오류: 통로의 오류, 할당 실패(쓰지 않는 상태로 남는다).
    Result<void> Hold(AssetId texture) noexcept;
    // Hold 한 번을 되돌린다. 마지막이면 다음 ReleaseRetired가 놓는다.
    void Drop(AssetId texture) noexcept;

    // 올라온 텍스처를 잇는다. 이미 쓰던 id가 바뀌었으면 참이고, 그러면 다음 Update 앞에
    // ReleaseRetired를 부른다.
    bool Update() noexcept;
    // Update가 할 일이 있는가다.
    bool NeedsUpdate() const noexcept;
    // 앞 판의 id와 아무도 쓰지 않는 텍스처를 놓는다. 그 id를 쓰는 브러시가 없어야 한다.
    void ReleaseRetired() noexcept;

    MaterialNodeTextureState StateOf(AssetId texture) const noexcept;
    // 이은 UI 텍스처다(Ready가 아니면 NoUiTexture).
    ui::UiTextureId Find(AssetId texture) const noexcept;

private:
    struct Entry {
        AssetId asset{};
        uint32 users = 0;
        MaterialNodeTextureState state = MaterialNodeTextureState::Waiting;
        render::RenderHandle handle{};
        uint32 baseMip = 0;
        ui::UiTextureId texture = ui::NoUiTexture;
    };

    const Entry* FindEntry(AssetId texture) const noexcept;
    Entry* FindEntry(AssetId texture) noexcept;
    // reading이 entry가 이은 것과 다른가다.
    static bool IsStale(const Entry& entry, const MaterialNodeTextureReading& reading) noexcept;

    SharedPtr<MaterialNodeTextureAccess> access_;
    Array<Entry> entries_;
    // 앞 판의 UI 텍스처다.
    Array<ui::UiTextureId> retired_;
};

} // namespace rocks::editor
