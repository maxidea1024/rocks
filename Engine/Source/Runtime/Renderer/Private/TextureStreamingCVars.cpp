#include "TextureStreamingCVars.h"

#include <RenderData/TextureStreamingSettings.h>
#include <Renderer/RendererSettings.h>

// 범위는 상주 계획이 받는 값의 범위 안이다. 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace texture_streaming_cvars_detail {

namespace {

constexpr TextureStreamingSettings Defaults;

} // namespace

constinit CVar<bool> EnableVar =
    cvar::Var("render.texture_streaming.enable", Defaults.enabled)
        .Help("Streams texture mips by the size textures are drawn at; false keeps every mip of "
              "every used texture in memory (UE r.TextureStreaming).");

constinit CVar<int32> PoolSizeVar =
    cvar::Var("render.texture_streaming.pool_size_mb", static_cast<int32>(Defaults.poolMebibytes))
        .Help("Memory in MiB that streamed and other textures share; 0 sets no limit (UE "
              "r.Streaming.PoolSize).")
        .Range(0, 1 << 20);

constinit CVar<int32> VramPercentVar =
    cvar::Var("render.texture_streaming.vram_percent", static_cast<int32>(Defaults.vramPercent))
        .Help("Part of the video memory in percent that the pool may use; 0 ignores the video "
              "memory and uses pool_size_mb alone (UE r.Streaming.PoolSizeVRAMPercentage).")
        .Range(0, 100);

constinit CVar<int32> VramReserveVar =
    cvar::Var("render.texture_streaming.vram_reserve_mb",
              static_cast<int32>(Defaults.vramReserveMebibytes))
        .Help("Upper limit in MiB of the video memory that vram_percent leaves unused (UE "
              "r.Streaming.VRAMPercentageClamp).")
        .Range(0, 1 << 20);

constinit CVar<bool> LimitToVramVar =
    cvar::Var("render.texture_streaming.limit_to_vram", Defaults.limitToVram)
        .Help("Shrinks the pool to the video memory that is left; false only grows it when there "
              "is room (UE r.Streaming.LimitPoolSizeToVRAM).");

constinit CVar<int32> TemporaryVar =
    cvar::Var("render.texture_streaming.temporary_mb",
              static_cast<int32>(Defaults.temporaryMebibytes))
        .Help("Limit in MiB of the new textures that running mip transfers create (UE "
              "r.Streaming.MaxTempMemoryAllowed).")
        .Range(1, 1 << 20);

constinit CVar<int32> FramesPerUpdateVar =
    cvar::Var("render.texture_streaming.frames_per_update",
              static_cast<int32>(Defaults.framesPerUpdate))
        .Help(
            "Frames one update of the texture residency takes. Every 100000 recorded uses add one "
            "(UE r.Streaming.FramesForFullUpdate).")
        .Range(1, 1000);

constinit CVar<int32> MipBiasVar =
    cvar::Var("render.texture_streaming.mip_bias", static_cast<int32>(Defaults.mipBias))
        .Help("Top mips that streamed textures never load. Terrain maps and hierarchical LOD "
              "textures keep theirs (UE r.Streaming.MipBias without per texture bias).")
        .Range(0, 16);

constinit CVar<float> BoostVar =
    cvar::Var("render.texture_streaming.boost", Defaults.boost)
        .Help("Scale of the texture size the scene asks for: above 1 loads more mips, below 1 "
              "fewer (UE r.Streaming.Boost).")
        .Range(0.01f, 100.0f);

constinit CVar<float> HiddenScaleVar =
    cvar::Var("render.texture_streaming.hidden_scale", Defaults.hiddenScale)
        .Help("Scale of the texture size asked for by what is not on screen: 0.5 drops one mip, "
              "1 ignores visibility (UE r.Streaming.HiddenPrimitiveScale).")
        .Range(0.01f, 1.0f);

constinit CVar<float> MaxHiddenBoostVar =
    cvar::Var("render.texture_streaming.max_hidden_boost", Defaults.maxHiddenBoost)
        .Help("Largest zoom of a view that also raises the size asked for by what is not on "
              "screen (UE r.Streaming.MaxHiddenPrimitiveViewBoost).")
        .Range(1.0f, 100.0f);

constinit CVar<float> MaxScreenSizeVar =
    cvar::Var("render.texture_streaming.max_screen_size", Defaults.maxScreenSize)
        .Help("Upper limit of the view width in pixels the wanted texture size is computed with; "
              "0 uses the width of the view (UE r.Streaming.MaxEffectiveScreenSize).")
        .Range(0.0f, 100000.0f);

constinit CVar<int32> GroupQualityVar =
    cvar::Var("render.texture_group.quality_level", Defaults.groupQualityLevel)
        .Help("Quality level 0-3 (low, medium, high, epic) whose texture group size limit streamed "
              "textures keep to; -1 uses none (UE r.TextureGroupQualityLevel).")
        .Range(-1, 3);

constinit CVar<int32> GroupMaxQualityVar =
    cvar::Var("render.texture_group.max_quality_level", Defaults.groupMaxQualityLevel)
        .Help("Highest level quality_level can reach; its size limit applies to every texture, "
              "streamed or not; -1 sets none (UE r.TextureGroupMaxQualityLevel).")
        .Range(-1, 3)
        .ConsoleReadOnly();

constinit CVar<int32> GroupMemoryTierVar =
    cvar::Var("render.texture_group.memory_tier", static_cast<int32>(Defaults.groupMemoryTier))
        .Help("Texture group limits for devices with little memory: 0 none, 1 smaller, 2 smallest. "
              "Device profiles set it by the memory of the system.")
        .Range(0, 2)
        .ConsoleReadOnly();

} // namespace texture_streaming_cvars_detail

Result<void> RegisterTextureStreamingCVars(config::ConfigContext& context) noexcept {
    namespace cvars = texture_streaming_cvars_detail;
    return context.Register(
        cvars::EnableVar, cvars::PoolSizeVar, cvars::VramPercentVar, cvars::VramReserveVar,
        cvars::LimitToVramVar, cvars::TemporaryVar, cvars::FramesPerUpdateVar, cvars::MipBiasVar,
        cvars::BoostVar, cvars::HiddenScaleVar, cvars::MaxHiddenBoostVar, cvars::MaxScreenSizeVar,
        cvars::GroupQualityVar, cvars::GroupMaxQualityVar, cvars::GroupMemoryTierVar);
}

TextureStreamingSettings TextureStreamingSettingsFromCVars() noexcept {
    namespace cvars = texture_streaming_cvars_detail;
    TextureStreamingSettings settings;
    settings.enabled = cvars::EnableVar.Get();
    settings.poolMebibytes = static_cast<uint32>(cvars::PoolSizeVar.Get());
    settings.vramPercent = static_cast<uint32>(cvars::VramPercentVar.Get());
    settings.vramReserveMebibytes = static_cast<uint32>(cvars::VramReserveVar.Get());
    settings.limitToVram = cvars::LimitToVramVar.Get();
    settings.temporaryMebibytes = static_cast<uint32>(cvars::TemporaryVar.Get());
    settings.framesPerUpdate = static_cast<uint32>(cvars::FramesPerUpdateVar.Get());
    settings.mipBias = static_cast<uint32>(cvars::MipBiasVar.Get());
    settings.groupQualityLevel = cvars::GroupQualityVar.Get();
    settings.groupMaxQualityLevel = cvars::GroupMaxQualityVar.Get();
    settings.groupMemoryTier = static_cast<uint32>(cvars::GroupMemoryTierVar.Get());
    settings.boost = cvars::BoostVar.Get();
    settings.hiddenScale = cvars::HiddenScaleVar.Get();
    settings.maxHiddenBoost = cvars::MaxHiddenBoostVar.Get();
    settings.maxScreenSize = cvars::MaxScreenSizeVar.Get();
    return settings;
}

} // namespace rocks::render
