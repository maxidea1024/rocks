#pragma once

#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "RuntimeMaterialTestSupport.h"
#include "TextureRenderCacheRig.h"

#include <RenderData/RenderTargetDraw.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.h>
#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Rendering/RenderTargetDrawing.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// World의 창구로 render target에 그리는 시험이 함께 쓰는 장치다(Docs/Design/RenderTargetTexture
// 7장): 텍스처 캐시, 장면, 렌더러 대신 답하는 lane.
namespace rocks::test::render_target_draw_test_support {

using namespace rocks::asset_test;
using namespace rocks::texture_cache_test;
using namespace rocks::test::runtime_material_test_support;
using render_scene_test_support::FakeResources;
using render_scene_test_support::MaterialAsset;
using render_scene_test_support::SceneRig;

inline constexpr uint64 TargetA = 41;
inline constexpr uint32 TargetWidth = 8;
inline constexpr uint32 TargetHeight = 4;
// 보내지 못했다는 답이다.
inline constexpr usize NotSent = 1000;

// 부른 done의 수와 마지막 결과다.
struct DoneLog {
    RenderTargetDrawDone Watch(Allocator& allocator) noexcept {
        auto made =
            RenderTargetDrawDone::TryCreate(allocator, [this](Result<void> result) noexcept {
                ++calls;
                error = result ? ErrorCode::None : result.Error();
            });
        CHECK(made);
        return made ? Move(made.Value()) : RenderTargetDrawDone{};
    }

    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
};

// 텍스처 캐시 하나와 장면 하나다. 장면이 먼저 닫힌다.
struct DrawRig {
    bool Begin(const RenderTargetTextureDesc& desc) noexcept {
        if (!parent.ready || !textures.ready || !textures.AddRenderTarget({TargetA}) ||
            !textures.Start()) {
            return false;
        }

        parent.Install(rig.resources);
        rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        rig.resources.targetCache = textures.cache.Get();
        if (!rig.Begin()) {
            return false;
        }

        auto made = Targets().Create(desc);
        target = made ? made.Value() : RuntimeRenderTargetId{};
        return made.IsOk() && Send() == 0;
    }

    bool Begin() noexcept {
        return Begin(Desc());
    }

    static RenderTargetTextureDesc Desc() noexcept {
        RenderTargetTextureDesc desc;
        desc.sizeX = TargetWidth;
        desc.sizeY = TargetHeight;
        desc.format = RenderTargetTextureFormat::RGBA16Float;
        return desc;
    }

    RenderTargetScene& Targets() noexcept {
        return rig.scene->RenderTargets();
    }

    // 한 프레임을 보내고 실린 요청 수를 돌려준다. 요청은 sent에 남는다.
    usize Send(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        sent.Clear();
        if (!rig.Frame(frame) || frame.packets.Size() != 1 ||
            !sent.TryAppend(frame.packets[0].targetDraws.requests)) {
            return NotSent;
        }

        oldestLive = frame.packets[0].targetDraws.oldestLive;
        materialAdds += frame.packets[0].changes.materialAdds.Size();
        materialRemoves += frame.packets[0].changes.materialRemoves.Size();
        rig.connection->Commit(accepted);
        return sent.Size();
    }

    // 렌더 lane처럼 결과를 게시하고 호스트처럼 통지를 넘긴다.
    bool Answer(uint64 number, ErrorCode error = ErrorCode::None, bool isWritten = false) noexcept {
        return rig.lane
                   .PostReadbackResult(render::RenderBlob{}, render::EncodeRenderTargetDrawTag(
                                                                 {number, error, isWritten}))
                   .IsOk() &&
               PassNotices();
    }

    bool PassNotices() noexcept {
        Array<render::RenderNotice> notices(rig.allocator);
        if (!rig.lane.Notices().TakeAll(notices)) {
            return false;
        }

        rig.connection->DeliverResults(notices.View());
        return true;
    }

    // 요청 하나를 그리고 번호를 돌려준다(실패면 0).
    uint64 Draw(const SceneMaterialRef& material, DoneLog* done = nullptr) noexcept {
        auto drawn = Targets().DrawMaterial(target, material,
                                            done != nullptr ? done->Watch(rig.allocator)
                                                            : RenderTargetDrawDone{});
        return drawn ? drawn.Value() : 0;
    }

    uint64 ContentRevision() noexcept {
        TextureRenderInfo info;
        return textures.cache->Find(target, info) ? info.contentRevision : 0;
    }

    uint32 Users() noexcept {
        const RuntimeRenderTargetStore::Record* record = Targets().Store().Find(target);
        return record != nullptr ? record->users : 0;
    }

    TextureRenderCacheRig textures;
    SceneRig rig;
    ParentMaterial parent{rig.allocator};
    RuntimeRenderTargetId target;
    Array<render::RenderTargetDrawRequest> sent{rig.allocator};
    uint64 oldestLive = 0;
    usize materialAdds = 0;
    usize materialRemoves = 0;
};

} // namespace rocks::test::render_target_draw_test_support
