#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/Object.h>
#include <World/PostProcess/PostProcessAssets.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/PostProcess/PostProcessVolumeTypes.h>

namespace rocks {

class PostProcessComponent;
class World;

} // namespace rocks

namespace rocks::editor {

// World 하나의 후처리 볼륨을 마지막으로 본 값이다(Docs/Design/RocksStrata 37장 37.13절 STD358).
// 후처리는 렌더 packet에 실리지 않고 view를 채울 때 읽으므로, Realtime이 꺼진 viewport가 다시
// 그리도록 값이 바뀐 것을 여기서 알아챈다.
class ScenePostProcessState {
public:
    ScenePostProcessState(Allocator& allocator, const World& world) noexcept;

    const World* Owner() const noexcept {
        return world_;
    }

    // world의 볼륨이 지난번 부른 때와 다른가다. 다르면 지금 값을 기억한다. 처음에는 빈 World를 본
    // 것으로 친다. 기억하지 못하면(OutOfMemory) 참이고, 다음에도 참일 수 있다.
    bool Update(World& world) noexcept;

private:
    struct Volume {
        explicit Volume(Allocator& allocator) noexcept : assets(allocator) {
        }

        ObjectHandle component;
        PostProcessVolumeProperties properties;
        Mat4d placement;
        PostProcessSettings settings;
        PostProcessAssets assets;
    };

    static bool IsSame(const Volume& volume, const PostProcessComponent& component) noexcept;
    bool IsCurrent(World& world) const noexcept;
    Result<void> Remember(World& world) noexcept;

    const World* world_;
    Array<Volume> volumes_;
};

} // namespace rocks::editor
