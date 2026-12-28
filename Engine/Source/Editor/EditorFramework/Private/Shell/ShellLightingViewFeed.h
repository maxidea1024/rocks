#pragma once

#include <Core/Containers/Array.h>
#include <EditorFramework/Shell/ShellLightingViews.h>
#include <Ignis/LightmapTexelMarkLoader.h>
#include <WorldIntegration/Rendering/RenderUnbuiltLightmapQuery.h>

namespace rocks {

class IgnisValidityProvider;
class RenderSceneSubsystem;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class EditorLevelSession;

// 구운 조명을 보는 보기 모드(Lightmap Density, Stationary Light Overlap, Lightmap Texel State)의
// 자료를 만들어 편집 World의 렌더 장면에 넘긴다(Docs/Design/Ignis 14.19.7절). 그 모드를 쓰는
// viewport가 없으면 일하지 않는다. Tryout World에는 넘기지 않는다.
//
// 예(셸 RunWindows):
//   ... 장면을 그리기 직전, 유효성 갱신 뒤: views.Update(validity.Provider());
//   ... 프레임 갱신: views.Tick();
//
// 수명: levels와 assets, Update에 준 provider는 이 객체보다 오래 산다. 부서질 때 편집 World에 넘긴
// 것을 거둔다. UI 스레드 전용이다.
class ShellLightingViewFeed final : public ShellLightingViews {
public:
    ShellLightingViewFeed(Allocator& allocator, EditorLevelSession& levels,
                          const EditorAssetSession& assets) noexcept;
    ~ShellLightingViewFeed() override;

    ShellLightingViewFeed(const ShellLightingViewFeed&) = delete;
    ShellLightingViewFeed& operator=(const ShellLightingViewFeed&) = delete;

    // 달라진 자료를 만들어 넘긴다. 레벨을 끄는 동안처럼 문서가 프레임마다 바뀌면 멈출 때까지
    // 미룬다. provider가 null이면(유효성 판정을 걸지 못했으면) 굽지 않은 물체를 답하지 않는다.
    void Update(IgnisValidityProvider* provider) noexcept;

    // 안내할 것이 바뀌었으면 알린다.
    void Tick() noexcept;

    // 만들거나 알릴 것이 남았다(셸 유휴 대기 판정).
    bool HasPendingWork() const noexcept {
        return isWaiting_ || isMissingShown_ != texelMarks_.IsMissing();
    }

    Result<void> SetViewMode(const void* viewport, render::RenderViewMode mode) noexcept override;
    void RemoveViewport(const void* viewport) noexcept override;

    bool IsMissingTexelStates() const noexcept override {
        return isMissingShown_;
    }

    MulticastDelegate<void()>& OnTexelStatesChanged() noexcept override {
        return changed_;
    }

private:
    struct Viewport {
        const void* viewport = nullptr;
        render::RenderViewMode mode = render::RenderViewMode::Lit;
    };

    // 넘긴 겹침 목록을 만든 때다.
    struct OverlapInput {
        uint64 document = 0;
        uint64 lights = 0;

        bool operator==(const OverlapInput&) const noexcept = default;
    };

    bool IsUsed(render::RenderViewMode mode) const noexcept;
    // 앞 World에 넘긴 것을 잊는다.
    void Forget() noexcept;
    void UpdateTexelMarks(World& world, RenderSceneSubsystem& scene) noexcept;
    void UpdateOverlap(World& world, RenderSceneSubsystem& scene) noexcept;
    void UpdateUnbuilt(RenderSceneSubsystem& scene) noexcept;
    Result<void> SendTexelMarks(RenderSceneSubsystem& scene) const noexcept;
    Result<void> SendOverlap(World& world, RenderSceneSubsystem& scene) const noexcept;
    static RenderUnbuiltLightmap FindUnbuilt(void* context, World& world,
                                             ObjectHandle component) noexcept;

    Allocator& allocator_;
    EditorLevelSession& levels_;
    const EditorAssetSession& assets_;
    IgnisValidityProvider* provider_ = nullptr;
    Array<Viewport> viewports_;
    LightmapTexelMarkLoader texelMarks_;
    MulticastDelegate<void()> changed_;
    uint64 generation_ = 0;
    // 문서의 판과, 그것이 앞 프레임과 같은지다.
    uint64 document_ = 0;
    bool isSettled_ = false;
    // 렌더 장면에 넘긴 texel 상태의 번호다.
    uint64 sentTexelMarks_ = 0;
    bool hasTexelMarks_ = false;
    OverlapInput sentOverlap_;
    bool hasOverlap_ = false;
    // 굽지 않은 물체를 마지막으로 묻게 한 때다.
    uint64 askedDocument_ = 0;
    uint64 askedAssets_ = 0;
    uint64 askedTexelMarks_ = 0;
    bool hasQuery_ = false;
    bool isWaiting_ = false;
    bool isMissingShown_ = false;
};

} // namespace rocks::editor
