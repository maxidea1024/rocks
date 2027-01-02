#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorWindowHost.h"

#include "../Skeleton/SkeletalMeshViewTool.h"
#include "MeshLodSourceEdit.h"

#include <Core/Move.h>
#include <UiCore/Element.h>

namespace rocks::editor {

MeshEditorWindowHost::MeshEditorWindowHost(Args&& args) noexcept : args_(Move(args)) {
    target_.Set(MeshEditorKind::Skeletal, *args_.document, *args_.commands, args_.mesh);
}

MeshEditorWindowHost::~MeshEditorWindowHost() noexcept {
    if (hidMesh_) {
        (void)args_.preview->SetMeshShown(true);
    }

    if (hasOverlay_) {
        (void)args_.viewTool->SetExtensionOverlay({});
    }
}

EditDocument& MeshEditorWindowHost::Document() const noexcept {
    return *args_.document;
}

EditCommands& MeshEditorWindowHost::Commands() const noexcept {
    return *args_.commands;
}

ObjectHandle MeshEditorWindowHost::Mesh() const noexcept {
    return args_.mesh;
}

EditorAssetSession* MeshEditorWindowHost::Assets() const noexcept {
    return args_.assets;
}

uint32 MeshEditorWindowHost::LodCount() const noexcept {
    return CountSourceLods(target_);
}

bool MeshEditorWindowHost::CanEditLod(uint32 lod) const noexcept {
    return args_.assets != nullptr && CanEditLodSource(target_, lod);
}

Result<void> MeshEditorWindowHost::ReadLodSource(uint32 lod, MeshSource& source) const noexcept {
    return editor::ReadLodSource(target_, lod, source);
}

Result<void> MeshEditorWindowHost::WriteLodSource(uint32 lod, const MeshSource& source) noexcept {
    return args_.assets != nullptr
               ? editor::WriteLodSource(target_, *args_.document, *args_.assets, lod, source)
               : Result<void>::Failure(ErrorCode::NotReady);
}

ui::DockManager& MeshEditorWindowHost::Docks() const noexcept {
    return *args_.docks;
}

const SharedPtr<ui::TextShaper>& MeshEditorWindowHost::Shaper() const noexcept {
    return args_.shaper;
}

AssetEditorWindow* MeshEditorWindowHost::Window() const noexcept {
    return args_.window;
}

config::ConfigContext* MeshEditorWindowHost::Settings() const noexcept {
    return args_.settings;
}

const ui::BindingManager* MeshEditorWindowHost::Bindings() const noexcept {
    return args_.bindings;
}

EditorCommands* MeshEditorWindowHost::ShellCommands() const noexcept {
    return args_.shellCommands;
}

ModuleLease MeshEditorWindowHost::Lease() const noexcept {
    return args_.lease;
}

EditorPreviewViewport& MeshEditorWindowHost::Viewport() const noexcept {
    return *args_.preview->Viewport();
}

EditorPreviewScene* MeshEditorWindowHost::Scene() const noexcept {
    return args_.preview->Scene();
}

Result<void> MeshEditorWindowHost::VisitMesh(const MeshVisit& visit) const noexcept {
    return args_.preview->VisitSkeletalMesh(visit);
}

Result<void> MeshEditorWindowHost::SetMeshShown(bool shown) noexcept {
    auto done = args_.preview->SetMeshShown(shown);
    if (done) {
        hidMesh_ = !shown;
    }

    return done;
}

uint32 MeshEditorWindowHost::Lod() const noexcept {
    const MeshPreviewState& state = *args_.previewState;
    return state.Lod() == MeshPreviewState::AutoLod ? state.MinimumLod() : state.DrawnLod();
}

void MeshEditorWindowHost::SetLod(uint32 lod) noexcept {
    args_.previewState->SetLod(static_cast<int32>(lod));
}

MulticastDelegate<void()>& MeshEditorWindowHost::OnPreviewChanged() noexcept {
    return args_.previewState->OnChanged();
}

Result<void>
MeshEditorWindowHost::SetViewportOverlay(const SharedPtr<ui::Element>& overlay) noexcept {
    auto done = args_.viewTool->SetExtensionOverlay(overlay);
    hasOverlay_ = done && overlay;
    return done;
}

const SkeletonModel& MeshEditorWindowHost::Skeleton() const noexcept {
    return args_.skeleton->Model();
}

SkeletonSelection& MeshEditorWindowHost::BoneSelection() noexcept {
    return args_.skeleton->Selection();
}

MulticastDelegate<void()>& MeshEditorWindowHost::OnSkeletonChanged() noexcept {
    return args_.skeleton->OnModelChanged();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
