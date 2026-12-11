#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// subsurface profile atlas 텍스처다(Docs/Design/Renderer 32.6.10절 RS9b1b2b).
namespace rocks::render {

namespace {

// 장면 atlas를 한 번도 만들지 못했을 때 셰이딩이 읽는 기본 profile 한 행 atlas다(32.6.13절 RS9b2a —
// 1×1이면 열 3·5·34 이상 Load가 범위 밖이다). 원인(값 반영 실패)은 호출자가 이미 Error로 남겼다.
Result<GraphTexture>
CreateDefaultSubsurfaceProfileAtlas(RenderGraph& graph, graphics::PixelFormat format,
                                    SubsurfaceSamplingChannel channel) noexcept {
    uint16 row[SubsurfaceAtlasRowValues] = {};
    // 행 0과 같은 값이다(RenderSubsurfaceProfileTable 기본 행 — UE 기본 사람 피부).
    if (auto built = BuildSubsurfaceProfileRow(material::DefaultSkinSubsurfaceProfile(), channel,
                                               SubsurfaceAtlasEncodingFor(format),
                                               Span<uint16>(row, SubsurfaceAtlasRowValues));
        !built) {
        return Result<GraphTexture>::Failure(built.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(SubsurfaceAtlasRowValues / 4);
    desc.height = 1;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "SubsurfaceProfileAtlasDefault");
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0, AsBytes(Span<const uint16>(row, SubsurfaceAtlasRowValues)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

} // namespace

Result<void> RendererGpu::PrepareSubsurfaceProfileAtlas(graphics::Device& device,
                                                        const RenderHandleTable& handles,
                                                        RenderGraph& graph, SceneBuffers& buffers,
                                                        Array<RenderHandle>& retired,
                                                        GraphTexture& out) noexcept {
    out = GraphTexture{};
    // 형식은 장치 능력으로 한 번 고른다(투과 열을 선형 필터로 읽는다 — 32.6.2절).
    if (subsurfaceAtlasFormat_ == graphics::PixelFormat::Unknown) {
        subsurfaceAtlasFormat_ = SubsurfaceProfileAtlasFormat(
            device.GetPixelFormatCaps(graphics::PixelFormat::RGBA16Unorm));
        if (subsurfaceAtlasFormat_ != graphics::PixelFormat::RGBA16Unorm) {
            Log::Info(LogRenderer,
                      "Renderer subsurface profile atlas uses RGBA16Float: RGBA16Unorm "
                      "is not filterable on this device");
        }
    }

    // 값은 렌더러 전역이다(첫 장면이 반영하면 같은 프레임의 다음 장면에는 바뀐 행이 없다).
    if (auto updated = subsurfaceAtlas_.Update(renderer_->SubsurfaceProfiles(),
                                               renderer_->GetSubsurfaceSamplingChannel(),
                                               SubsurfaceAtlasEncodingFor(subsurfaceAtlasFormat_));
        !updated) {
        if (!subsurfaceAtlasUpdateReported_) {
            subsurfaceAtlasUpdateReported_ = true;
            Log::Error(LogRenderer,
                       "Subsurface profile atlas could not be updated: {Error}; the previous "
                       "values stay until an update succeeds",
                       ErrorCodeName(updated.Error()));
        }
    } else {
        subsurfaceAtlasUpdateReported_ = false;
    }

    // 한 번도 만들지 못했으면 장면 atlas가 없다(위 Error — 다음 프레임에 다시 한다). 셰이딩은 기본
    // profile 한 행을 읽는다.
    if (subsurfaceAtlas_.Height() == 0) {
        auto fallback = CreateDefaultSubsurfaceProfileAtlas(
            graph, subsurfaceAtlasFormat_, renderer_->GetSubsurfaceSamplingChannel());
        if (!fallback) {
            return Result<void>::Failure(fallback.Error());
        }

        out = fallback.Value();
        return Result<void>::Success();
    }

    if (!buffers.subsurfaceAtlas.IsNull() &&
        buffers.subsurfaceAtlasRevision == subsurfaceAtlas_.Revision()) {
        auto state = handles.State(buffers.subsurfaceAtlas);
        // 셰이딩이 읽으므로 장치 자원이 이어진 handle만 import한다(반사 capture 배열과 같다).
        if (state && state.Value() == RenderResourceState::Ready) {
            auto imported = graph.ImportTexture(buffers.subsurfaceAtlas, "SubsurfaceProfileAtlas");
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            out = imported.Value();
            return Result<void>::Success();
        }

        // 지난 그래프가 실패해 텍스처가 없거나(아직 이어지지 않은 것 포함) handle을 읽지 못했다 —
        // 같은 값으로 다시 만든다.
        if (state) {
            Log::Warning(LogRenderer,
                         "Subsurface profile atlas texture is not ready (state {State}); it is "
                         "recreated",
                         static_cast<uint32>(state.Value()));
        } else {
            Log::Warning(LogRenderer,
                         "Subsurface profile atlas handle state is unreadable ({Error}); the "
                         "texture is recreated",
                         ErrorCodeName(state.Error()));
        }
    }

    // 옛 handle을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다(export 뒤에는 실패하지 않는다).
    const RenderHandle previous = buffers.subsurfaceAtlas;
    if (!previous.IsNull()) {
        if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 1); !reserved) {
            return reserved;
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(SubsurfaceAtlasRowValues / 4);
    desc.height = subsurfaceAtlas_.Height();
    desc.format = subsurfaceAtlasFormat_;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "SubsurfaceProfileAtlas");
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, AsBytes(subsurfaceAtlas_.Values()));
        !uploaded) {
        return uploaded;
    }

    auto exported = graph.ExportTexture(texture.Value());
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    if (!previous.IsNull()) {
        (void)retired.TryPushBack(previous);
    }

    buffers.subsurfaceAtlas = exported.Value();
    buffers.subsurfaceAtlasHeight = subsurfaceAtlas_.Height();
    buffers.subsurfaceAtlasRevision = subsurfaceAtlas_.Revision();
    out = texture.Value();
    return Result<void>::Success();
}

RendererGpu::SubsurfaceAtlasHandles
RendererGpu::LatestSubsurfaceProfileAtlas(RenderSceneId scene) const noexcept {
    SubsurfaceAtlasHandles out;
    if (const SceneBuffers* buffers = FindScene(scene)) {
        out.texture = buffers->subsurfaceAtlas;
        out.height = buffers->subsurfaceAtlasHeight;
        out.format = out.texture.IsNull() ? graphics::PixelFormat::Unknown : subsurfaceAtlasFormat_;
    }

    return out;
}

} // namespace rocks::render
