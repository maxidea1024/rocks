#pragma once

#include "../MeshEditTarget.h"
#include "../Preview/MeshPreview.h"
#include "../Preview/MeshPreviewState.h"
#include "../Skeleton/SkeletonState.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorMesh/MeshEditorHost.h>

namespace rocks::editor {

class SkeletalMeshViewTool;

// 확장 하나에 주는 창의 모습이다(Docs/Design/MeshModeling 4.1절). 포인터는 확장이 부서질 때까지
// 산다. 부서지면서 숨긴 메시를 다시 보인다.
class MeshEditorWindowHost final : public MeshEditorHost {
public:
    struct Args {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        EditorAssetSession* assets = nullptr;
        ui::DockManager* docks = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        AssetEditorWindow* window = nullptr;
        config::ConfigContext* settings = nullptr;
        const ui::BindingManager* bindings = nullptr;
        EditorCommands* shellCommands = nullptr;
        ModuleLease lease{};
        MeshPreview* preview = nullptr;
        MeshPreviewState* previewState = nullptr;
        SharedPtr<SkeletonState> skeleton{};
        SkeletalMeshViewTool* viewTool = nullptr;
    };

    explicit MeshEditorWindowHost(Args&& args) noexcept;
    ~MeshEditorWindowHost() noexcept override;

    MeshEditorWindowHost(const MeshEditorWindowHost&) = delete;
    MeshEditorWindowHost& operator=(const MeshEditorWindowHost&) = delete;

    EditDocument& Document() const noexcept override;
    EditCommands& Commands() const noexcept override;
    ObjectHandle Mesh() const noexcept override;
    EditorAssetSession* Assets() const noexcept override;
    uint32 LodCount() const noexcept override;
    bool CanEditLod(uint32 lod) const noexcept override;
    Result<void> ReadLodSource(uint32 lod, MeshSource& source) const noexcept override;
    Result<void> WriteLodSource(uint32 lod, const MeshSource& source) noexcept override;
    ui::DockManager& Docks() const noexcept override;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept override;
    AssetEditorWindow* Window() const noexcept override;
    config::ConfigContext* Settings() const noexcept override;
    const ui::BindingManager* Bindings() const noexcept override;
    EditorCommands* ShellCommands() const noexcept override;
    ModuleLease Lease() const noexcept override;
    EditorPreviewViewport& Viewport() const noexcept override;
    EditorPreviewScene* Scene() const noexcept override;
    Result<void> VisitMesh(const MeshVisit& visit) const noexcept override;
    Result<void> SetMeshShown(bool shown) noexcept override;
    uint32 Lod() const noexcept override;
    void SetLod(uint32 lod) noexcept override;
    MulticastDelegate<void()>& OnPreviewChanged() noexcept override;
    Result<void> SetViewportOverlay(const SharedPtr<ui::Element>& overlay) noexcept override;
    const SkeletonModel& Skeleton() const noexcept override;
    SkeletonSelection& BoneSelection() noexcept override;
    MulticastDelegate<void()>& OnSkeletonChanged() noexcept override;

private:
    Args args_;
    MeshEditTarget target_;
    bool hidMesh_ = false;
    bool hasOverlay_ = false;
};

} // namespace rocks::editor
