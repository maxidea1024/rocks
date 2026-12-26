#pragma once

#include "ShellUnsavedEditsHost.h"

namespace rocks::editor {

class AssetEditing;
class ShellAssetRefresh;
class ShellAssetSource;
class ShellSceneConnection;

// ShellUnsavedEdits가 쓰는 셸 재료다: 에셋 편집 세션, 에셋 원천, viewport 장면 연결. 원천과 장면
// 연결이 선 뒤에만 쓴다. 수명: 생성자 인자는 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class ShellUnsavedEditsView final : public ShellUnsavedEditsHost {
public:
    ShellUnsavedEditsView(AssetEditing& editing, ShellAssetSource& source,
                          const ShellSceneConnection& scene) noexcept;

    // 저장된 에셋을 viewport에 알리는 쪽이다. 그것이 사라지기 전에 nullptr로 뗀다.
    void SetAssetRefresh(const ShellAssetRefresh* refresh) noexcept {
        refresh_ = refresh;
    }

    bool IsEditing() const noexcept override;
    bool IsUpdating() const noexcept override;
    bool HasShownSaved(AssetId asset,
                       const PackageFingerprint& fingerprint) const noexcept override;
    Result<void> PrepareCopy(AssetId asset) noexcept override;
    Result<void> UseCopy(AssetId asset, StringView absolutePath) noexcept override;
    Result<void> UsePreviewCopy(AssetId preview, AssetId original, StringView absolutePath,
                                const AssetCopyUse& use) noexcept override;
    Result<void> UseSaved(AssetId asset) noexcept override;
    bool IsReading(StringView absolutePath) const noexcept override;
    Result<void> Refresh(Span<const AssetId> assets) noexcept override;

private:
    AssetEditing& editing_;
    ShellAssetSource& source_;
    const ShellSceneConnection& scene_;
    const ShellAssetRefresh* refresh_ = nullptr;
};

} // namespace rocks::editor
