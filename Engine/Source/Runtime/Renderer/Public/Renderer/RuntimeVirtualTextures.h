#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RuntimeVirtualTextureValues.h>
#include <Renderer/RuntimeVirtualTextureLayout.h>
#include <Renderer/VirtualTexturePreloadRequest.h>
#include <Renderer/VirtualTextureSettings.h>
#include <Renderer/VirtualTextureSystem.h>

namespace rocks::render {

class RenderVirtualTextureVolumeTable;
class VirtualTextureDamage;
class VirtualTextureGpu;
struct RenderVirtualTextureVolumeDesc;
struct SceneGpuFrame;

// 볼륨 하나에서 만들 가상 텍스처의 모양이다. 모양이 같으면 같은 가상 텍스처를 계속 쓴다.
struct RuntimeVirtualTextureShape {
    RuntimeVirtualTextureValues values;
    // 로컬 [0, 1]³ 상자 → 세계 변환이다. 로컬 X가 U, Y가 V, Z가 그릴 깊이다.
    Transform localToWorld;
    RuntimeVirtualTextureLayout layout;
    // level 0의 타일 수다.
    IntVec2 tiles{1, 1};
    uint32 maxLevel = 0;

    bool operator==(const RuntimeVirtualTextureShape& other) const noexcept;
};

// 볼륨(localToWorld는 [0, 1]³ 상자 → 세계)에서 세계 상자 world가 닿는 UV 범위다. 볼륨과 겹치지
// 않으면 없다. 볼륨의 축이 눌려 되돌릴 수 없으면 전체다.
ROCKS_RENDERER_API Optional<VirtualTextureRegion>
RuntimeVirtualTextureRegion(const Transform& localToWorld, const Box<double>& world) noexcept;

// 세계 상자 world가 바뀌었을 때 다시 그릴 UV 범위다. 위와 같지만 0과 1로 자르지 않는다. 가장자리
// 페이지는 테두리에 볼륨 바로 밖의 물체도 그리므로, 닿는 페이지는 테두리를 아는 쪽
// (VirtualTextureSystem::Invalidate)이 정한다. 깊이가 겹치지 않으면 없다.
ROCKS_RENDERER_API Optional<VirtualTextureRegion>
RuntimeVirtualTextureDamageRegion(const Transform& localToWorld, const Box<double>& world) noexcept;

// 만든 가상 텍스처다. 없앨 때까지 바뀌지 않는다.
struct RuntimeVirtualTextureSurface {
    RenderVirtualTextureId texture;
    RenderSceneId scene;
    RuntimeVirtualTextureShape shape;
};

// 페이지의 내용을 그리는 쪽이다(Docs/Design/VirtualTexture 6장). 렌더러가 구현하고 모든 가상
// 텍스처가 함께 쓴다. 함수의 뜻은 VirtualTextureProducer와 같다.
//
// 스레드: 렌더 lane 전용이다.
class RuntimeVirtualTexturePainter {
public:
    // 이 모양의 페이지를 그릴 준비를 한다(셰이더와 파이프라인 열기). 가상 텍스처를 만들기 전과,
    // 만든 뒤에도 프레임마다 부르므로 이미 연 것은 바로 성공해야 한다. OutOfMemory와 NotReady가
    // 아닌 오류는 되풀이해도 같다는 뜻이고, 있던 가상 텍스처도 없앤다. 까닭은 구현이 한 번 알린다.
    virtual Result<void> Open(const SceneGpuFrame& frame,
                              const RuntimeVirtualTextureShape& shape) noexcept = 0;

    virtual bool Prepare(const RuntimeVirtualTextureSurface& surface,
                         const VirtualTexturePage& page) noexcept = 0;

    virtual Result<void> Paint(const RuntimeVirtualTextureSurface& surface,
                               const VirtualTextureProduceContext& context,
                               Span<const VirtualTexturePageTarget> pages) noexcept = 0;

protected:
    ~RuntimeVirtualTexturePainter() = default;
};

// 장면의 볼륨에서 런타임 가상 텍스처를 만들고, 볼륨이 바뀌면 새것으로 바꾼다
// (Docs/Design/VirtualTexture 5.5절). 새것이 준비될 때까지 옛것을 남겨 화면이 비지 않는다. 렌더러
// 하나에 하나이고 모든 장면이 함께 쓴다.
//
// 사용 예(프레임마다):
//   textures.SetSettings(settings.textures);
//   textures.BeginFrame(frame);
//   runtimeTextures.Update(frame, scene, renderScene.VirtualTextureVolumes(), settings, textures);
//   textures.Update(scene, frame.number);
//   ...
//   const VirtualTextureId id = runtimeTextures.Visible(scene, texture);   // 셰이더에 묶을 것
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RuntimeVirtualTextures {
public:
    // painter는 이 객체보다 오래 산다.
    RuntimeVirtualTextures(Allocator& allocator, RuntimeVirtualTexturePainter& painter) noexcept;

    RuntimeVirtualTextures(const RuntimeVirtualTextures&) = delete;
    RuntimeVirtualTextures& operator=(const RuntimeVirtualTextures&) = delete;

    // 장면의 고른 볼륨에 맞춘다. 만들지 못한 것은 Error를 남기고 없는 것으로 둔다. 이 장면의
    // VirtualTextureGpu::Update 앞에 부른다.
    void Update(const SceneGpuFrame& frame, const RenderSceneId& scene,
                const RenderVirtualTextureVolumeTable& volumes,
                const RuntimeVirtualTextureSettings& settings,
                VirtualTextureGpu& textures) noexcept;

    // 장면이 바뀐 범위에 닿는 페이지를 다시 그리게 한다. 보이는 것과 준비 중인 것 모두다. Update
    // 뒤, 이 장면의 VirtualTextureGpu::Update 앞에 부른다. damage는 부른 쪽이 비운다.
    void Invalidate(const RenderSceneId& scene, const VirtualTextureDamage& damage,
                    VirtualTextureGpu& textures, uint64 frame) const noexcept;

    // 장면이 받은 미리 부르기를 가져가고 requests를 비운다(8.4절). 다음 Update가 그 가상 텍스처가
    // 보일 때 시작하고, 그 뒤의 Update가 결과를 적는다. 준비하던 것으로 바뀌면 바뀐 것에 다시
    // 부른다.
    void TakePreloads(const RenderSceneId& scene,
                      Array<VirtualTexturePreloadRequest>& requests) noexcept;

    // 장면의 것을 모두 잊는다. 끝나지 않은 미리 부르기는 실패한다. 가상 텍스처 자체는
    // VirtualTextureGpu::RemoveScene이 없앤다.
    void RemoveScene(const RenderSceneId& scene) noexcept;

    // 모두 잊는다. 끝나지 않은 미리 부르기는 실패한다. VirtualTextureGpu::Release를 함께 부른다.
    void Clear() noexcept {
        preloads_.Clear();
        entries_.Clear();
    }

    // 셰이더에 보일 가상 텍스처다. 처음 것이 아직 준비되지 않았거나 만들지 못했으면 null이다. 한 번
    // 보인 것은 풀이 비워져 다시 그리는 동안에도 돌려준다(VirtualTextureGpu::Binding의 ready로
    // 묶을지 정한다).
    VirtualTextureId Visible(const RenderSceneId& scene,
                             RenderVirtualTextureId texture) const noexcept;

    // Visible이 돌려주는 가상 텍스처의 모양이다. 없으면 null이다. 다음 Update까지 산다.
    const RuntimeVirtualTextureSurface*
    VisibleSurface(const RenderSceneId& scene, RenderVirtualTextureId texture) const noexcept;

    // 보이는 것 대신 들어올 것이다. 없으면 null이다.
    VirtualTextureId Preparing(const RenderSceneId& scene,
                               RenderVirtualTextureId texture) const noexcept;

    // 이 장면에 texture를 담는 가상 텍스처가 있는지다(보이는 것이나 준비 중인 것). Update 뒤에도
    // 없으면 만들지 못한 것이다.
    bool Exists(const RenderSceneId& scene, RenderVirtualTextureId texture) const noexcept {
        const Entry* entry = Find(scene, texture);
        return entry != nullptr && (entry->visible || entry->preparing);
    }

    // 이 장면의 가상 텍스처 수다. 만들지 못한 것은 세지 않는다.
    uint32 Count(const RenderSceneId& scene) const noexcept;

    // 이 장면에서 texture를 담는 가상 텍스처(보이는 것과 준비 중인 것)마다 visit(id, surface)를
    // 부른다.
    template <typename Visitor>
    void ForEach(const RenderSceneId& scene, RenderVirtualTextureId texture,
                 Visitor&& visit) const noexcept {
        const Entry* entry = Find(scene, texture);
        if (entry == nullptr) {
            return;
        }

        if (entry->visible) {
            visit(entry->visible->id, entry->visible->surface);
        }

        if (entry->preparing) {
            visit(entry->preparing->id, entry->preparing->surface);
        }
    }

private:
    // 가상 텍스처 하나다. 주소가 바뀌지 않아야 VirtualTextureGpu가 생산자로 잡을 수 있다.
    class Instance final : public VirtualTextureProducer {
    public:
        Instance(const RuntimeVirtualTextureSurface& description,
                 RuntimeVirtualTexturePainter& painterUsed) noexcept
            : surface(description), painter(&painterUsed) {
        }

        bool Prepare(const VirtualTexturePage& page) noexcept override {
            return painter->Prepare(surface, page);
        }

        Result<void> Produce(const VirtualTextureProduceContext& context,
                             Span<const VirtualTexturePageTarget> pages) noexcept override {
            return painter->Paint(surface, context, pages);
        }

        VirtualTextureId id;
        RuntimeVirtualTextureSurface surface;
        RuntimeVirtualTexturePainter* painter;
    };

    struct Entry {
        RenderSceneId scene;
        RenderVirtualTextureId texture;
        UniquePtr<Instance> visible;
        UniquePtr<Instance> preparing;
        // 마지막 Update가 원한 모양이다. 볼륨이 멈췄는지 보는 데 쓴다.
        RuntimeVirtualTextureShape wanted;
        // 만들지 못했다고 알렸는지다. 자리가 달라지는 모양으로 바뀌거나 만들고 나면 지운다.
        bool reported = false;
        // 마지막으로 만들지 못한 까닭이다. 만들었으면 None이다.
        ErrorCode error = ErrorCode::None;
    };

    struct Preload {
        RenderSceneId scene;
        VirtualTexturePreloadRequest request;
        // running을 부른 가상 텍스처다. 시작하지 않았으면 null이다.
        VirtualTextureId target;
        VirtualTexturePreloadId running;
    };

    const Entry* Find(const RenderSceneId& scene, RenderVirtualTextureId texture) const noexcept;
    Entry* Find(const RenderSceneId& scene, RenderVirtualTextureId texture) noexcept;
    static void Drop(UniquePtr<Instance>& instance, VirtualTextureGpu& textures,
                     Array<RenderHandle>& retired) noexcept;
    // 볼륨이 없어진 것을 없앤다.
    void DropUnused(const RenderSceneId& scene, const RenderVirtualTextureVolumeTable& volumes,
                    bool enabled, VirtualTextureGpu& textures,
                    Array<RenderHandle>& retired) noexcept;
    void UpdateEntry(const SceneGpuFrame& frame, Entry& entry,
                     const RuntimeVirtualTextureShape& shape, VirtualTextureGpu& textures) noexcept;
    void UpdatePreloads(const RenderSceneId& scene, const RenderVirtualTextureVolumeTable& volumes,
                        bool enabled, VirtualTextureGpu& textures) noexcept;
    // 끝났으면(실패와 취소도) 참이다.
    bool AdvancePreload(Preload& preload, const RenderVirtualTextureVolumeTable& volumes,
                        bool enabled, VirtualTextureGpu& textures) const noexcept;
    // 엔진 셰이더를 바꾼 뒤처럼, 있지만 더는 채울 수 없는 것을 없앤다.
    void DropUnfillable(const SceneGpuFrame& frame, UniquePtr<Instance>& instance,
                        VirtualTextureGpu& textures) noexcept;
    // entry.wanted를 만들어 준비 중인 자리에 둔다.
    Result<void> Create(const SceneGpuFrame& frame, Entry& entry,
                        VirtualTextureGpu& textures) noexcept;

    Allocator* allocator_;
    RuntimeVirtualTexturePainter* painter_;
    Array<Entry> entries_;
    // 받은 순서다.
    Array<Preload> preloads_;
};

} // namespace rocks::render
