#include "VirtualTextureCVars.h"

#include <Config/CVar.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/VirtualTextureSettings.h>

// 런타임 가상 텍스처의 설정이다(Docs/Design/VirtualTexture 3.7절 — UE r.VT.*). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace virtual_texture_cvars_detail {

constexpr RuntimeVirtualTextureSettings Defaults;
constexpr VirtualTextureBudget DefaultBudget;
// 에디터의 예산이다. 고치는 동안 결과가 바로 보여야 하므로 넉넉하다.
constexpr int32 EditorPages = 32;
constexpr int32 EditorContinuousUpdates = 8;
constexpr int32 EditorCellChanges = 32;
constexpr int32 MaxPages = 4096;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.virtual_texture.enabled", Defaults.enabled)
        .Help("Draw runtime virtual textures. When off, materials that read them see the default "
              "values and primitives stay in the main pass (UE r.VirtualTextures).");

constinit CVar<bool> StatisticsVar =
    cvar::Var("render.virtual_texture.stats", Defaults.showStatistics)
        .Help("Write the page counts and the use of the pools of runtime virtual textures at the "
              "top right of every view (UE stat VirtualTexturing).");

constinit CVar<int32> FeedbackTileSizeVar =
    cvar::Var("render.virtual_texture.feedback_tile_size",
              static_cast<int32>(Defaults.textures.feedbackTileSize))
        .Help("Side of the screen tile, in pixels, that asks for one page in each frame. It is "
              "rounded up to a power of two (UE r.vt.FeedbackFactor).")
        .Range(4, 64);

constinit CVar<int32> PagesVar =
    cvar::Var("render.virtual_texture.max_pages_per_frame", static_cast<int32>(DefaultBudget.pages))
        .Help("New pages drawn for each scene in one frame (UE r.VT.MaxUploadsPerFrame).")
        .Range(1, MaxPages);

constinit CVar<int32> EditorPagesVar =
    cvar::Var("render.virtual_texture.max_pages_per_frame_in_editor", EditorPages)
        .Help("The same limit for the views of the editor (UE r.VT.MaxUploadsPerFrameInEditor).")
        .Range(1, MaxPages);

constinit CVar<int32> LockedPagesVar =
    cvar::Var("render.virtual_texture.max_locked_pages_per_frame",
              static_cast<int32>(DefaultBudget.lockedPages))
        .Help("Coarse pages that always stay in memory, drawn for each scene in one frame.")
        .Range(1, MaxPages);

constinit CVar<int32> ContinuousUpdatesVar =
    cvar::Var("render.virtual_texture.max_continuous_updates_per_frame",
              static_cast<int32>(DefaultBudget.continuousUpdates))
        .Help("Visible pages of continuously updated virtual textures drawn again in one frame "
              "when nothing else needs the budget (UE r.VT.MaxContinuousUpdatesPerFrame).")
        .Range(0, MaxPages);

constinit CVar<int32> EditorContinuousUpdatesVar =
    cvar::Var("render.virtual_texture.max_continuous_updates_per_frame_in_editor",
              EditorContinuousUpdates)
        .Help("The same limit for the views of the editor (UE "
              "r.VT.MaxContinuousUpdatesPerFrameInEditor).")
        .Range(0, MaxPages);

constinit CVar<int32> CellChangesVar =
    cvar::Var("render.virtual_texture.max_cell_changes_per_frame",
              static_cast<int32>(DefaultBudget.cellChanges))
        .Help("Regions of adaptive virtual textures that get a larger page table in one frame, for "
              "each scene (UE r.VT.AVT.MaxAllocPerFrame).")
        .Range(1, MaxPages);

constinit CVar<int32> EditorCellChangesVar =
    cvar::Var("render.virtual_texture.max_cell_changes_per_frame_in_editor", EditorCellChanges)
        .Help("The same limit for the views of the editor.")
        .Range(1, MaxPages);

constinit CVar<int32> PageFreeThresholdVar =
    cvar::Var("render.virtual_texture.page_free_threshold",
              static_cast<int32>(DefaultBudget.pageFreeThreshold))
        .Help("A page used within this number of frames is not replaced (UE "
              "r.VT.PageFreeThreshold).")
        .Range(0, 1000);

constinit CVar<int32> DirtyKeepFramesVar =
    cvar::Var("render.virtual_texture.dirty_keep_mapped_frames",
              static_cast<int32>(DefaultBudget.dirtyKeepFrames))
        .Help("Frames that a page waiting to be drawn again keeps showing its old content.")
        .Range(0, 1000);

constinit CVar<int32> PoolSizeVar =
    cvar::Var("render.virtual_texture.pool_size_mb",
              static_cast<int32>(Defaults.textures.poolSizeMegabytes))
        .Help("Memory of one page pool, in megabytes. Virtual textures with the same tile size and "
              "formats share a pool (UE r.VT.PoolSizeScale and the pool settings of a project).")
        .Range(1, 4096);

constinit CVar<float> MipBiasVar =
    cvar::Var("render.virtual_texture.mip_bias", Defaults.textures.mipBias)
        .Help("Added to the level that every virtual texture shows. Larger values are blurrier.")
        .Range(-4.0f, 12.0f);

constinit CVar<int32> MaxAnisotropyVar =
    cvar::Var("render.virtual_texture.max_anisotropy",
              static_cast<int32>(Defaults.textures.maxAnisotropy))
        .Help("How far the level follows the shorter side of a stretched pixel. Larger values keep "
              "slanted surfaces sharper; 1 follows the longer side (UE r.VT.MaxAnisotropy).")
        .Range(1, 16);

constinit CVar<int32> TileCountBias0Var =
    cvar::Var("render.virtual_texture.tile_count_bias_0", Defaults.tileCountBias[0])
        .Help("Added to the tile count (log2) of volumes in scalability group 0 (UE "
              "r.VT.RVT.TileCountBias).")
        .Range(-12, 12);

constinit CVar<int32> TileCountBias1Var =
    cvar::Var("render.virtual_texture.tile_count_bias_1", Defaults.tileCountBias[1])
        .Help("Added to the tile count (log2) of volumes in scalability group 1.")
        .Range(-12, 12);

constinit CVar<int32> TileCountBias2Var =
    cvar::Var("render.virtual_texture.tile_count_bias_2", Defaults.tileCountBias[2])
        .Help("Added to the tile count (log2) of volumes in scalability group 2.")
        .Range(-12, 12);

} // namespace virtual_texture_cvars_detail

Result<void> RegisterVirtualTextureCVars(config::ConfigContext& context) noexcept {
    namespace cvars = virtual_texture_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::StatisticsVar, cvars::FeedbackTileSizeVar, cvars::PagesVar,
        cvars::EditorPagesVar, cvars::LockedPagesVar, cvars::ContinuousUpdatesVar,
        cvars::EditorContinuousUpdatesVar, cvars::CellChangesVar, cvars::EditorCellChangesVar,
        cvars::PageFreeThresholdVar, cvars::DirtyKeepFramesVar, cvars::PoolSizeVar,
        cvars::MipBiasVar, cvars::MaxAnisotropyVar, cvars::TileCountBias0Var,
        cvars::TileCountBias1Var, cvars::TileCountBias2Var);
}

RuntimeVirtualTextureSettings VirtualTextureSettingsFromCVars() noexcept {
    namespace cvars = virtual_texture_cvars_detail;
    RuntimeVirtualTextureSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.showStatistics = cvars::StatisticsVar.Get();
    settings.tileCountBias[0] = cvars::TileCountBias0Var.Get();
    settings.tileCountBias[1] = cvars::TileCountBias1Var.Get();
    settings.tileCountBias[2] = cvars::TileCountBias2Var.Get();
    VirtualTextureSettings& textures = settings.textures;
    textures.feedbackTileSize = static_cast<uint32>(cvars::FeedbackTileSizeVar.Get());
    textures.poolSizeMegabytes = static_cast<uint32>(cvars::PoolSizeVar.Get());
    textures.mipBias = cvars::MipBiasVar.Get();
    textures.maxAnisotropy = static_cast<uint32>(cvars::MaxAnisotropyVar.Get());
    textures.budget.pages = static_cast<uint32>(cvars::PagesVar.Get());
    textures.budget.lockedPages = static_cast<uint32>(cvars::LockedPagesVar.Get());
    textures.budget.continuousUpdates = static_cast<uint32>(cvars::ContinuousUpdatesVar.Get());
    textures.budget.cellChanges = static_cast<uint32>(cvars::CellChangesVar.Get());
    textures.budget.pageFreeThreshold = static_cast<uint32>(cvars::PageFreeThresholdVar.Get());
    textures.budget.dirtyKeepFrames = static_cast<uint32>(cvars::DirtyKeepFramesVar.Get());
    return settings;
}

void UseEditorVirtualTextureBudget(RuntimeVirtualTextureSettings& settings) noexcept {
    namespace cvars = virtual_texture_cvars_detail;
    VirtualTextureBudget& budget = settings.textures.budget;
    budget.pages = static_cast<uint32>(cvars::EditorPagesVar.Get());
    budget.continuousUpdates = static_cast<uint32>(cvars::EditorContinuousUpdatesVar.Get());
    budget.cellChanges = static_cast<uint32>(cvars::EditorCellChangesVar.Get());
}

} // namespace rocks::render
