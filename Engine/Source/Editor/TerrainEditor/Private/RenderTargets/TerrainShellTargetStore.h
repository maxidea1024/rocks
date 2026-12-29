#pragma once

#include "TerrainTargetStore.h"

namespace rocks {

class TextureRenderCache;

namespace editor {

class ShellExtensions;

} // namespace editor

// 셸 장면의 텍스처 캐시로 만든 TerrainTargetStore다(Docs/Design/Terrain 17.7절). 셸이 장치를 열고
// 레벨을 그릴 준비가 됐을 때만 IsReady다.
//
// 수명: extensions가 더 오래 산다. 잡은 것은 셸이 떨어지기 전에 놓는다.
class TerrainShellTargetStore final : public TerrainTargetStore {
public:
    explicit TerrainShellTargetStore(editor::ShellExtensions& extensions) noexcept
        : extensions_(extensions) {
    }

    bool IsAttached() const noexcept override;
    bool IsReady() const noexcept override;
    Result<void> Acquire(const AssetId& target) noexcept override;
    void Release(const AssetId& target) noexcept override;
    Result<RenderTargetWriteTarget> Describe(const AssetId& target) noexcept override;
    Result<void> Clear(const AssetId& target, const LinearColor& color) noexcept override;
    Result<void> Upload(const AssetId& target, const TerrainFileSize& size, usize rowBytes,
                        Span<const uint8> bytes) noexcept override;
    Result<void> Finish(const AssetId& target) noexcept override;
    Result<uint64> Read(const AssetId& target) noexcept override;
    Result<RenderTargetRead> Take(uint64 number) noexcept override;
    void Cancel(uint64 number) noexcept override;

private:
    // 지금의 캐시다. 없거나 끝났으면 null이다.
    TextureRenderCache* Textures() const noexcept;

    editor::ShellExtensions& extensions_;
};

} // namespace rocks
