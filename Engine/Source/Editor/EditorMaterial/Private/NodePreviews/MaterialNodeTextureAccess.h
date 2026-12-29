#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderHandle.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::editor {

class ShellTexturePreview;

enum class MaterialNodeTextureState : uint8 {
    // 읽거나 올리는 중이다.
    Waiting,
    Ready,
    Failed
};

struct MaterialNodeTextureReading {
    MaterialNodeTextureState state = MaterialNodeTextureState::Waiting;
    // 새 판으로 바뀌면 달라진다(Ready일 때만 뜻이 있다).
    render::RenderHandle handle{};
    // 올라온 가장 큰 mip이다. 읽지 못했던 큰 mip이 뒤에 올라오면 handle은 그대로고 이것만 바뀐다.
    uint32 baseMip = 0;
};

// 노드 그림이 텍스처 에셋을 UI 텍스처로 얻는 통로다. 셸에서는 ShellTexturePreview이고, 시험은
// 대역을 준다. 함수의 뜻과 순서는 ShellTexturePreview의 같은 이름 함수와 같다.
class MaterialNodeTextureAccess {
public:
    virtual ~MaterialNodeTextureAccess() noexcept = default;

    virtual Result<void> Acquire(AssetId texture) noexcept = 0;
    virtual void Release(AssetId texture) noexcept = 0;
    virtual MaterialNodeTextureReading Read(AssetId texture) const noexcept = 0;
    virtual Result<ui::UiTextureId> Share(AssetId texture) noexcept = 0;
    virtual void Unshare(ui::UiTextureId texture) noexcept = 0;
};

// 셸 텍스처 서비스를 쓰는 통로다. textures는 통로보다 오래 산다.
Result<SharedPtr<MaterialNodeTextureAccess>>
MakeShellNodeTextureAccess(Allocator& allocator, ShellTexturePreview& textures) noexcept;

} // namespace rocks::editor
