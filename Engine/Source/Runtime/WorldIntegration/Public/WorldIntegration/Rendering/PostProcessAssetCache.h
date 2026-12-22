#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/PostCurve.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <World/PostProcess/PostProcessVolumeBlending.h>

namespace rocks {

class RenderSceneConnection;
class World;
struct ComponentAssetReady;
struct PostProcessAssets;

// World의 후처리 원천(World::PostProcessSources)이 가리키는 텍스처와 커브를 읽어 두고, view가 고른
// 층의 것을 render::PostSettings에 싣는다(Docs/Design/Renderer 51.9.3절 PP6a2).
// RenderSceneSubsystem이 하나씩 갖는다 — 호스트는 ApplyWorldPostProcess(PostProcessView.h)를 쓴다.
//
// - 텍스처는 장면 연결의 사용자로, 커브는 World의 ComponentAssetLoader로 잡는다. 표지가 켜진 참조만
//   잡으며, 참조가 바뀌거나 원천이 사라지면 놓는다.
// - 아직 읽는 중인 에셋은 그 층의 그 항목만 건너뛴다(아래 층 값이 남는다). 쓸 수 없는 에셋(실패,
//   cube가 아닌 cubemap, 키 16개를 넘는 커브 …)은 한 번 경고하고 건너뛴다.
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API PostProcessAssetCache {
public:
    explicit PostProcessAssetCache(Allocator& allocator) noexcept;
    ~PostProcessAssetCache() noexcept;

    PostProcessAssetCache(const PostProcessAssetCache&) = delete;
    PostProcessAssetCache& operator=(const PostProcessAssetCache&) = delete;

    // 원천이 지금 가리키는 에셋에 맞게 잡고 놓는다. 프레임마다 BuildFrame 창 밖에서 부른다.
    void Prepare(World& world, RenderSceneConnection& connection) noexcept;

    // 모두 놓는다(연결을 떼기 전).
    void Clear(World& world, RenderSceneConnection& connection) noexcept;

    // 층의 에셋을 차례로 post에 싣는다. view를 채우는 동안(Prepare 뒤, 같은 프레임) 부른다. 실은
    // handle은 그 프레임 packet이 렌더 lane에서 끝날 때까지 유효하다.
    void Apply(World& world, const RenderSceneConnection& connection,
               Span<const PostProcessLayer> layers, render::PostSettings& post) noexcept;

    // 커브 읽기 통지다(ComponentAssetLoader가 부르는 함수에서 온다).
    void CurveReady(const ComponentAssetReady& ready) noexcept;

    // 에셋을 잡은 원천 수다(시험·진단).
    usize SourceCount() const noexcept {
        return records_.Size();
    }

private:
    static constexpr usize TextureSlotCount = 8;
    static constexpr usize CurveSlotCount = 3;

    struct TextureUse {
        AssetId asset{};
        // 연결 사용자를 잡았는가와, 쓸 수 없음을 알렸는가다.
        bool used = false;
        bool reported = false;
    };

    struct CurveUse {
        AssetId asset{};
        // 읽기를 마쳐 curve가 유효한가다.
        bool ready = false;
        render::PostCurve curve;
    };

    struct Record {
        ObjectHandle source;
        TextureUse textures[TextureSlotCount];
        CurveUse curves[CurveSlotCount];
        // 이번 Prepare에서 본 원천인가와, 하위 객체 경로·가득 찬 cubemap 목록을 알렸는가다.
        bool seen = false;
        bool pathReported = false;
        bool cubemapsFullReported = false;
    };

    // 원천 하나가 지금 원하는 에셋이다.
    struct Wanted {
        AssetId textures[TextureSlotCount];
        AssetId curves[CurveSlotCount];
        bool any = false;
        bool hasObjectPath = false;
    };

    static Wanted WantedOf(const PostProcessAssets& assets) noexcept;
    Record* Find(ObjectHandle source) noexcept;
    void Update(World& world, RenderSceneConnection& connection, Record& record,
                const Wanted& wanted) noexcept;
    // 그 자리를 지금 바꿀 수 있으면 참과 텍스처(빈 참조면 빈 ref)다. 읽는 중이거나 쓸 수 없으면
    // 거짓이다.
    bool ResolveTexture(const RenderSceneConnection& connection, Record* record, usize slot,
                        const PostProcessAssets& assets, render::RenderTextureRef& out) noexcept;
    void ApplyLayer(const RenderSceneConnection& connection, Record* record,
                    const PostProcessAssets& assets, float weight,
                    render::PostSettings& post) noexcept;

    Array<Record> records_;
    // 기록을 만들지 못했음을 알렸는가다.
    bool allocationReported_ = false;
};

} // namespace rocks
