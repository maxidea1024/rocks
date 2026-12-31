#pragma once

#include "../../StaticLightingWorld/Tests/LevelLightingRegistryFixture.h"
#include "RenderSceneTestSupport.h"

// 구운 조명을 가진 World와 가짜 렌더 자원을 묶은 시험 장면이다(Docs/Design/Renderer 30.6.11절 —
// 시험 지원, 공개 헤더가 아니다). 라이트맵 시험과 볼륨 라이트맵 시험이 나눠 쓴다.
namespace rocks::render_scene_lit_test {

using namespace rocks::lighting_registry_test;
using namespace rocks::test::render_scene_test_support;

inline void SetTextureState(FakeResources& resources, uint64 id,
                            TextureRenderState state) noexcept {
    FakeResources::Entry& entry = resources.Ensure(FixedId(id));
    entry.textureState = state;
    entry.dimension = graphics::TextureDimension::Texture2D;
}

inline constexpr uint64 HighQualityTextures[] = {LitTextureIds[0], LitTextureIds[2],
                                                 LitTextureIds[3]};
inline constexpr uint64 LowQualityTextures[] = {LitTextureIds[1], LitTextureIds[3]};

inline void MakeTexturesReady(FakeResources& resources, bool highQuality = true) noexcept {
    const Span<const uint64> textures = highQuality ? Span<const uint64>(HighQualityTextures)
                                                    : Span<const uint64>(LowQualityTextures);
    for (const uint64 texture : textures) {
        SetTextureState(resources, texture, TextureRenderState::Ready);
    }
}

// 등록부 World와 가짜 렌더 자원·연결을 묶는다.
struct LitRenderRig {
    explicit LitRenderRig(AssetEnv& env) noexcept : scene(env) {
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        laneStarted = lane.Start(config).IsOk();
    }

    ~LitRenderRig() {
        // 장면이 연결을 가리키므로 World를 먼저 없앤다.
        if (scene.world.Get() != nullptr) {
            CHECK(scene.world->Shutdown());
        }

        scene.world.Reset();
        connection.Reset();
        if (laneStarted) {
            CHECK(lane.Shutdown());
        }
    }

    bool Connect(bool highQuality = true) noexcept {
        Allocator& used = connectionAllocator != nullptr ? *connectionAllocator : allocator;
        auto made = UniquePtr<RenderSceneConnection>::TryMake(allocator, used, resources, lane);
        if (!laneStarted || !made || !made.Value()->Start()) {
            return false;
        }

        connection = Move(made.Value());
        connection->SetHighQualityLightmaps(highQuality);
        return true;
    }

    // 렌더 lane이 지금까지 받은 일을 모두 끝내게 한다.
    bool Settle() noexcept {
        auto marker = lane.PostMarker();
        return marker && lane.WaitMarker(marker.Value());
    }

    // 연결을 한 프레임 돌린다(accepted면 받아들인다).
    // views가 null이면 view가 없다.
    bool Frame(RenderSceneFrame& frame, bool accepted = true,
               RenderSceneViewSource views = nullptr) noexcept {
        (void)arena.Reset();
        connection->Update();
        const bool built = connection->BuildFrame(arena, views, nullptr, frame).IsOk();
        connection->Commit(built && accepted);
        return built;
    }

    // lane이 지금까지 받은 일을 끝낸 뒤 끝난 자원을 놓는다.
    bool SettleLane() noexcept {
        auto marker = lane.PostMarker();
        const bool reached = marker && lane.WaitMarker(marker.Value());
        connection->Update();
        return reached;
    }

    // source Level에 메시 MeshAsset을 가진 Static 메시 컴포넌트를 더한다(실패하면 null). 편입된
    // Static 컴포넌트는 메시를 바꿀 수 없으므로 여기서 정한다. 편입한 뒤의 SetTestMesh는 적재
    // 결과만 넣는다.
    ObjectHandle AuthorStaticMesh(const AuthoredLevel& source) noexcept {
        const ObjectHandle mesh = scene.AuthorLight<StaticMeshComponent>(source);
        const bool made = !mesh.IsNull() &&
                          SetTestMesh(*scene.author, allocator, mesh, MaterialAsset) &&
                          scene.MakeStatic(mesh);
        return made ? mesh : ObjectHandle{};
    }

    // 자료 LitAId를 쿠킹하고, source를 편입한 World에 렌더 장면을 붙여 시작한다. 편입한 Level이다.
    // beforePlay(ObjectHandle level)는 시작하기 전에 장면을 고친다.
    template <class Fn>
    ObjectHandle Play(const AuthoredLevel& source, const LitSpec& spec, Fn&& beforePlay) noexcept {
        if (!scene.Cook(Span<const LitSpec>(&spec, 1)) || !scene.MakeWorld(true, false, &render)) {
            return {};
        }

        World& world = *scene.world;
        subsystem = world.GetSubsystem<RenderSceneSubsystem>();
        if (subsystem == nullptr || !subsystem->AttachConnection(connection.Get())) {
            return {};
        }

        const ObjectHandle level = scene.Adopt(source, LitAId, {}, true);
        const bool played = !level.IsNull() && beforePlay(level) && world.BeginPlay().IsOk() &&
                            scene.rig.Settle() && world.Tick(1.0 / 60.0).IsOk();
        return played ? level : ObjectHandle{};
    }

    SystemAllocator allocator;
    // Connect 앞에 정하면 연결이 이것으로 할당한다. 장면보다 오래 산다.
    Allocator* connectionAllocator = nullptr;
    WorldSubsystemType render = RenderSceneSubsystem::Type();
    RenderSceneSubsystem* subsystem = nullptr;
    render::testing::RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    bool laneStarted = false;
    FakeResources resources;
    FrameArena arena{allocator};
    UniquePtr<RenderSceneConnection> connection;
    RegistryScene scene;
};

} // namespace rocks::render_scene_lit_test
