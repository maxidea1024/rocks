#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/SceneChangeList.h>
#include <WorldIntegration/Rendering/RenderLightmapTexelSource.h>

namespace rocks {

class RenderSceneConnection;

// 장면 하나의 라이트맵 texel 상태 목록이다(Docs/Design/Ignis 14.19.6절). 편집기가 텍스처 id로 준
// 상태를 갖고, 렌더러의 atlas 번호로 바꿔 packet에 싣는다. 목록이 바뀌었거나 상태가 있는 atlas의
// 번호가 바뀌었을 때만 싣는다.
//
// 사용 예(RenderSceneSubsystem):
//   texels.Set(sources);
//   texels.Build(*connection, arena, changes);   // packet마다
//   texels.Commit(accepted);
//   texels.Detach();                             // 연결을 뗄 때
class ROCKS_WORLDINTEGRATION_API RenderSceneLightmapTexels {
public:
    explicit RenderSceneLightmapTexels(Allocator& allocator) noexcept;

    RenderSceneLightmapTexels(const RenderSceneLightmapTexels&) = delete;
    RenderSceneLightmapTexels& operator=(const RenderSceneLightmapTexels&) = delete;

    // 목록을 통째로 바꾼다(상태를 묶어 복사한다). 빈 목록이면 놓는다. 오류: InvalidArgument(두
    // 텍스처가 모두 null, 크기가 0이거나 render::RenderLightmapTexelMaxSize를 넘음, 상태의 수가
    // 크기와 다름), 할당 실패. 실패하면 앞 목록이 남는다.
    Result<void> Set(Span<const RenderLightmapTexelSource> sources) noexcept;

    // 바뀐 것이 있으면 out에 싣는다. 오류: 할당 실패(다음에 다시 싣는다).
    Result<void> Build(const RenderSceneConnection& connection, FrameArena& arena,
                       render::SceneChangeList& out) noexcept;

    usize AtlasCount() const noexcept {
        return atlases_.Size();
    }

    // 앞 Build의 packet이 받아들여졌는지다. 거부되면 다음 Build가 다시 싣는다.
    void Commit(bool accepted) noexcept;

    // 연결이 떨어졌다. 목록은 남기고 새 장면에 다시 싣는다.
    void Detach() noexcept;

private:
    struct Atlas {
        explicit Atlas(Allocator& allocator) noexcept : words(allocator) {
        }

        AssetId hqCoefficients;
        AssetId lqCoefficients;
        uint32 width = 0;
        uint32 height = 0;
        // texel마다 4 bit다(render::RenderLightmapTexelMarksPerWord).
        Array<uint32> words;
    };

    // 렌더러의 atlas 하나가 atlases_의 어느 칸인가다.
    struct Mapping {
        render::RenderLightmapAtlasId id;
        uint32 atlas = 0;

        bool operator==(const Mapping&) const noexcept = default;
    };

    Array<Atlas> atlases_;
    // 마지막으로 실은 짝(번호 오름차순)과 그때 본 연결의 LightmapAtlasRevision이다.
    Array<Mapping> mappings_;
    uint64 atlasRevision_ = 0;
    // 짝이 같아도 다시 싣는다.
    bool isDirty_ = false;
    bool isInFlight_ = false;
};

} // namespace rocks
