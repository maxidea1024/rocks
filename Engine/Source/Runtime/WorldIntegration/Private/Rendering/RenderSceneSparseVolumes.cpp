#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include "RenderLightReader.h"
#include "SparseVolumeStreamingSettings.h"

// 이종 볼륨의 SVT 소비다(Docs/Design/Renderer 47.5g절 6 — HV8b): 머티리얼의 첫 SVT 파라미터를
// 찾아 연결 사용자를 잡고, 해상도·프레임 배치를 컴포넌트에 넣고, 프레임마다 스트리밍을 요청한다.
namespace rocks {

namespace {

constexpr LogCategory LogRenderSceneVolumes{"WorldIntegration.RenderScene"};

// 설정 문맥 없이 장면을 만드는 호스트(시험·도구)는 기본값이다.
float StreamingRequestMipBias() noexcept {
    if (config::detail::CurrentBinding().snapshot == nullptr) {
        return sparse_volume_streaming_settings::DefaultRequestMipBias;
    }

    return sparse_volume_streaming_settings::RequestMipBiasVar.Get();
}

} // namespace

Result<void> RenderSceneSubsystem::SetStreamingViews(Span<const render::ViewDesc> views) noexcept {
    // LOD의 목록은 SVT의 목록이 실패해도 바꾼다.
    Result<void> selected = SetLodViews(views);
    MeasureMeshes();
    streamingViews_.Clear();
    if (auto reserved = streamingViews_.TryReserve(views.Size()); !reserved) {
        return reserved;
    }

    for (const render::ViewDesc& view : views) {
        // 용량을 앞에서 잡았다.
        (void)streamingViews_.TryPushBack(SparseVolumeStreamingViewOf(view));
    }

    return selected;
}

void RenderSceneSubsystem::UseVolumeTexture(Light& light, AssetId wanted) noexcept {
    SparseVolumeUse& use = light.sparseVolume;
    if (use.texture == wanted) {
        return;
    }

    if (use.used) {
        connection_->UnuseSparseVolumeTexture(use.texture);
    }

    use = SparseVolumeUse{};
    use.texture = wanted;
    if (wanted.IsNull()) {
        return;
    }

    if (auto used = connection_->UseSparseVolumeTexture(wanted); !used) {
        use.reported = true;
        Log::Warning(LogRenderSceneVolumes,
                     "Sparse volume texture {Asset} of a heterogeneous volume could not be "
                     "requested ({Error}); it is not streamed",
                     wanted, ErrorCodeName(used.Error()));
        return;
    }

    use.used = true;
}

void RenderSceneSubsystem::PrepareSparseVolumes() noexcept {
    float mipBias = 0.0f;
    bool mipBiasRead = false;
    for (Light& light : lights_) {
        if (!light.live || light.role != static_cast<uint8>(RenderLightRole::HeterogeneousVolume)) {
            continue;
        }

        // 머티리얼이 올라오는 중이면 지금 SVT를 그대로 둔다. 머티리얼이 없거나 쓸 수 없으면 SVT도
        // 없다.
        AssetId wanted;
        MaterialRenderInfo material;
        if (light.material.used && connection_->FindMaterial(light.material.material, material)) {
            if (material.state == MaterialRenderState::Loading) {
                continue;
            }

            if (material.state == MaterialRenderState::Ready) {
                wanted = material.firstSparseVolumeTexture;
            }
        }

        UseVolumeTexture(light, wanted);
        SparseVolumeUse& use = light.sparseVolume;
        SparseVolumeTextureRenderInfo info;
        const bool found = use.used && connection_->FindSparseVolumeTexture(use.texture, info);
        if (found && info.state == SparseVolumeTextureRenderState::Loading) {
            continue;
        }

        if (found && info.state == SparseVolumeTextureRenderState::Ready) {
            if (!mipBiasRead) {
                mipBias = StreamingRequestMipBias();
                mipBiasRead = true;
            }

            StreamVolumeTexture(light, info, mipBias);
            continue;
        }

        if (found && !use.reported) {
            use.reported = true;
            Log::Warning(LogRenderSceneVolumes,
                         "Sparse volume texture {Asset} of a heterogeneous volume could not be "
                         "used ({Error}); the volume is drawn without it",
                         use.texture, ErrorCodeName(info.error));
        }

        (void)world_->With<HeterogeneousVolumeComponent>(
            light.component, [](HeterogeneousVolumeComponent& volume) noexcept {
                (void)volume.ApplySparseVolumeTexture(nullptr);
            });
    }
}

void RenderSceneSubsystem::StreamVolumeTexture(Light& light,
                                               const SparseVolumeTextureRenderInfo& ready,
                                               float mipBias) noexcept {
    const AssetId texture = light.sparseVolume.texture;
    const render::RenderSparseVolumeTextureDesc& desc = *ready.desc;
    const Span<const SparseVolumeTextureFramePlacement> placements = ready.placements;
    float frameRate = 0.0f;
    float frame = 0.0f;
    float mip = 0.0f;
    uint8 flags = 0;
    const auto applied = world_->With<HeterogeneousVolumeComponent>(
        light.component, [&](HeterogeneousVolumeComponent& volume) noexcept -> Result<void> {
            HeterogeneousVolumeSparseVolumeInfo info;
            info.sparseVolumeTexture = texture;
            info.volumeResolution = desc.volumeResolution;
            info.frameCount = static_cast<uint32>(desc.frames.Size());
            if (auto set = volume.ApplySparseVolumeTexture(&info); !set) {
                return set;
            }

            // mip은 프레임 배치를 넣기 전 bounds로 정한다(UE와 같은 순서).
            const auto& bounds = volume.Bounds();
            mip = OptimalSparseVolumeStreamingMip(
                streamingViews_.View(), bounds.origin, bounds.boxExtent, desc.volumeResolution,
                ready.mipCount, volume.StreamingMipBias() + mipBias);
            frame = volume.Frame();
            frameRate = volume.FrameRate();
            flags = static_cast<uint8>(
                (volume.IssuesBlockingRequests() ? render::RenderSparseVolumeTextureRequestBlocking
                                                 : 0u) |
                (volume.IsPlaying() ? render::RenderSparseVolumeTextureRequestHasFrameRate : 0u));

            // 범위 밖 프레임이면 배치를 그대로 둔다(UE GetFrameAndIssueStreamingRequest가 null).
            const int32 index = HeterogeneousVolumeComponent::SparseVolumeTextureFrameIndex(frame);
            if (index < 0 || static_cast<usize>(index) >= placements.Size()) {
                return Result<void>::Success();
            }

            const SparseVolumeTextureFramePlacement& placement =
                placements[static_cast<usize>(index)];
            return volume.ApplySparseVolumeTextureFrame(placement.volumeResolution,
                                                        placement.transform);
        });
    if (!applied) {
        if (!light.sparseVolume.reported) {
            light.sparseVolume.reported = true;
            Log::Warning(LogRenderSceneVolumes,
                         "Sparse volume texture {Asset} could not be applied to its heterogeneous "
                         "volume ({Error}); it is not streamed",
                         texture, ErrorCodeName(applied.Error()));
        }

        return;
    }

    const uint32 key = static_cast<uint32>(Hash<ObjectHandle>{}(light.component));
    if (auto requested = RequestSparseVolumeTexture(texture, key, frameRate, frame, mip, flags);
        !requested) {
        Log::Warning(LogRenderSceneVolumes,
                     "Sparse volume texture {Asset} could not be streamed this frame ({Error})",
                     texture, ErrorCodeName(requested.Error()));
    }
}

} // namespace rocks
