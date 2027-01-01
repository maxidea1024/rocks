#pragma once

#include "MaterialSceneSkinned.h"
#include "MaterialSceneVirtualShadowCache.h"

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstanceMatrix.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>

namespace sandbox {

inline constexpr rocks::uint32 VirtualShadowCacheBoxes = 6;
inline constexpr rocks::uint32 VirtualShadowCacheLights = 4;
// 감쇠 반경이 작아 화면 밖으로 나갈 수 있는 광원의 행이다.
inline constexpr rocks::uint32 VirtualShadowCacheSpotRow = 2;
// 화면에서 아주 작아 물체의 변화를 미루는 광원의 행이다(13.4절). Rigid에서만 그림자를 드리운다. 늘
// 변하는 물체가 곁에 있으면 밀린 것이 없는 프레임이 없어 두 그림을 견줄 수 없다.
inline constexpr rocks::uint32 VirtualShadowCacheSmallLampRow = 3;
inline constexpr rocks::uint32 VirtualShadowCacheSlots = 6;
inline constexpr rocks::uint32 VirtualShadowCacheMaxSections = 4;

// 장면 VC의 물체다. Column부터는 섞은 부분에만 있다.
enum class VirtualShadowCacheObject : rocks::uint8 {
    Floor,
    FirstBox,
    // 큰 Polyte 구다. 처음 자리에서 Hidden을 온전히 감싼다.
    Blocker = FirstBox + VirtualShadowCacheBoxes,
    // Blocker가 비켜야 그림자가 생기는 상자다(11장).
    Hidden,
    Polyte,
    Column,
    // 끄는 거리가 있는 WPO 상자다.
    Wave,
    // 그리는 거리가 있는 인스턴스 묶음이다.
    Group,
    Count
};

inline constexpr rocks::uint32 VirtualShadowCacheObjects =
    static_cast<rocks::uint32>(VirtualShadowCacheObject::Count);

// 물체가 쓰는 메시와 머티리얼이다. 부르는 쪽이 packet에 넣은 것의 id를 준다.
struct VirtualShadowCacheAssets {
    // 한 변 100 cm인 cube, 같은 cube이고 bounds만 넓은 것, 스킨 기둥, Polyte 구다.
    rocks::render::RenderMeshId cube;
    rocks::render::RenderMeshId offsetCube;
    rocks::render::RenderMeshId column;
    rocks::render::RenderMeshId polyte;
    rocks::uint32 polyteSections = 1;
    double polyteScale = 1.0;
    rocks::render::RenderMaterialId lit;
    rocks::render::RenderMaterialId masked;
    // 시간에 따라 위로 오르는 머티리얼(초마다 100 cm)이다.
    rocks::render::RenderMaterialId wave;
};

// 프레임 하나에 할 일이다.
struct VirtualShadowCacheFrame {
    rocks::render::ViewDesc view;
    // 장면이나 카메라가 바뀐 프레임인가다.
    bool hasEvent = false;
    // 두 그림을 견주는 프레임인가다. 거리 안으로 막 들어온 인스턴스가 있으면 견주지 않는다.
    bool compares = true;
    // 다시 그리는 페이지가 하나도 없어야 하는 프레임인가다.
    bool isStill = false;
    // 카메라가 돌아서 spot 광원이 화면 밖에 있는 프레임인가다.
    bool looksAway = false;
    // 지금의 장면으로 새로 연 렌더러와도 견주는 프레임인가다.
    bool checksFresh = false;
};

// 변경 목록이 가리키는 배열을 갖는다. 렌더러가 packet을 적용할 때까지 살아 있어야 하고 옮기지
// 않는다.
struct VirtualShadowCacheChanges {
    VirtualShadowCacheChanges() noexcept = default;
    VirtualShadowCacheChanges(const VirtualShadowCacheChanges&) = delete;
    VirtualShadowCacheChanges& operator=(const VirtualShadowCacheChanges&) = delete;

    // 채운 목록들을 changes에 묶는다. 다른 목록은 그대로 둔다.
    void Bind(rocks::render::SceneChangeList& changes) const noexcept;

    rocks::render::RenderInstanceId removes[VirtualShadowCacheObjects];
    rocks::render::RenderInstanceAdd adds[VirtualShadowCacheObjects];
    rocks::render::RenderMaterialId sections[VirtualShadowCacheObjects]
                                            [VirtualShadowCacheMaxSections];
    rocks::render::RenderInstanceTransform transforms[VirtualShadowCacheObjects];
    rocks::render::RenderInstanceFlagsUpdate flags[VirtualShadowCacheObjects];
    rocks::render::RenderMaterialAssignment materials[VirtualShadowCacheObjects];
    rocks::render::RenderSkinBone bones[SkinnedSceneBones];
    rocks::render::RenderSkinPose pose;
    rocks::render::RenderInstanceGroupUpdate group;
    rocks::render::RenderInstanceMatrix slotTransforms[VirtualShadowCacheSlots];
    rocks::uint32 slots[VirtualShadowCacheSlots] = {};
    rocks::uint32 slotGenerations[VirtualShadowCacheSlots] = {};
    rocks::uint8 slotFlags[VirtualShadowCacheSlots] = {};
    float slotRandoms[VirtualShadowCacheSlots] = {};
    rocks::render::RenderLightAdd lightAdds[VirtualShadowCacheLights];
    rocks::render::RenderLightUpdate lightUpdates[VirtualShadowCacheLights];
    rocks::render::RenderLightTransform lightTransforms[VirtualShadowCacheLights];
    rocks::uint32 removeCount = 0;
    rocks::uint32 addCount = 0;
    rocks::uint32 transformCount = 0;
    rocks::uint32 flagCount = 0;
    rocks::uint32 materialCount = 0;
    rocks::uint32 poseCount = 0;
    rocks::uint32 groupCount = 0;
    rocks::uint32 lightAddCount = 0;
    rocks::uint32 lightUpdateCount = 0;
    rocks::uint32 lightTransformCount = 0;
};

// 장면 VC가 프레임마다 어떻게 바뀌는지 정한다. 정해진 차례를 먼저 돌고, 씨앗이 정해진 난수로 고른
// 변화를 돈다(Docs/Design/VirtualShadows 9.9절). 장치를 모른다.
//
// 사용 예:
//   VirtualShadowCacheWorld world(part, assets);
//   while (!world.IsFinished()) {
//       const VirtualShadowCacheFrame frame = world.Advance();
//       VirtualShadowCacheChanges changes;
//       world.CollectChanges(changes);     // 지난 CollectChanges 뒤로 바뀐 것
//       changes.Bind(packet.changes);
//       // packet을 두 렌더러에 준다.
//   }
class VirtualShadowCacheWorld {
public:
    VirtualShadowCacheWorld(VirtualShadowCachePart part,
                            const VirtualShadowCacheAssets& assets) noexcept;

    bool IsFinished() const noexcept;
    // 다음 프레임으로 간다.
    VirtualShadowCacheFrame Advance() noexcept;
    // 지난 호출 뒤로 바뀐 것이다. 첫 호출은 장면 전체다.
    void CollectChanges(VirtualShadowCacheChanges& out) noexcept;
    // 지금의 장면 전체다. 새로 연 렌더러에 준다.
    void CollectScene(VirtualShadowCacheChanges& out) const noexcept;

private:
    enum class Stage : rocks::uint8 {
        Settle,
        Still,
        Unseen,
        Uncover,
        StepBack,
        ChangeKind,
        MoveLights,
        RestAndMoveNext,
        LeaveOffsetRange,
        RestAfterScript,
        Random,
        RestAfterRandom,
        Count
    };

    struct ObjectState {
        rocks::Vec3d position;
        double yaw = 0.0;
        rocks::uint32 generation = 1;
        bool present = false;
        bool visible = true;
        bool castsShadow = true;
        // 둘째 머티리얼을 쓰는가다. 상자는 lit과 masked를 바꾼다.
        bool alternate = false;
    };

    struct LightState {
        rocks::render::RenderLightKind kind = rocks::render::RenderLightKind::Point;
        // 제자리에서 옮긴 거리다. 방향광은 방향을 그만큼 기울인다(cm를 천으로 나눈 값).
        rocks::Vec3d offset;
    };

    struct State {
        ObjectState objects[VirtualShadowCacheObjects];
        LightState lights[VirtualShadowCacheLights];
        rocks::Vec3d slots[VirtualShadowCacheSlots];
        // 스킨 기둥을 굽힌 정도다.
        double bend = 0.0;
    };

    ObjectState& Object(VirtualShadowCacheObject object) noexcept {
        return state_.objects[static_cast<rocks::usize>(object)];
    }

    ObjectState& Box(rocks::uint32 index) noexcept {
        return state_
            .objects[static_cast<rocks::usize>(VirtualShadowCacheObject::FirstBox) + index];
    }

    // 이 부분에 있는 물체인가다.
    bool IsInPart(VirtualShadowCacheObject object) const noexcept;
    static rocks::uint32 StageFrames(VirtualShadowCachePart part, Stage stage) noexcept;

    // 단계의 step번째 프레임을 적용한다. 바뀐 것이 있으면 참이다.
    bool Play(Stage stage, rocks::uint32 step) noexcept;
    bool PlayRandom(rocks::uint32 step) noexcept;
    void PlayRandomChange() noexcept;
    void ResetCamera() noexcept;
    void MoveCamera(const rocks::Vec3d& location, double pitch, double yaw) noexcept;
    // -range 이상 range 미만이다.
    double Spread(double range) noexcept;
    rocks::Vec3d Spread(const rocks::Vec3d& range) noexcept;
    // 움직일 물체 하나를 고른다. 바닥은 고르지 않는다.
    VirtualShadowCacheObject PickObject() noexcept;
    // 이번 프레임에 그리는 거리를 넘었을 수 있는 인스턴스가 있는가다.
    bool CrossesGroupDistance() noexcept;

    rocks::Mat4d TransformOf(const State& state, VirtualShadowCacheObject object) const noexcept;
    rocks::render::RenderMaterialId MaterialOf(const State& state,
                                               VirtualShadowCacheObject object) const noexcept;
    rocks::render::RenderInstanceDesc DescOf(const State& state,
                                             VirtualShadowCacheObject object) const noexcept;
    rocks::render::RenderLightDesc LightOf(const State& state, rocks::uint32 light) const noexcept;
    // before에서 state_로 가는 변경이다. before가 null이면 장면 전체다.
    void Collect(const State* before, VirtualShadowCacheChanges& out) const noexcept;
    void CollectGroup(const State* before, VirtualShadowCacheChanges& out) const noexcept;
    void CollectLights(const State* before, VirtualShadowCacheChanges& out) const noexcept;

    VirtualShadowCachePart part_;
    VirtualShadowCacheAssets assets_;
    rocks::RandomStream random_;
    State state_;
    // 지난 CollectChanges가 알린 상태다.
    State sent_;
    bool hasSent_ = false;
    Stage stage_ = Stage::Settle;
    rocks::uint32 step_ = 0;
    rocks::uint32 frame_ = 0;
    rocks::Vec3d cameraLocation_;
    double cameraPitch_ = 0.0;
    double cameraYaw_ = 0.0;
    // 이번 프레임에 카메라가 건너뛰었는가다.
    bool cut_ = false;
    // 묶음의 인스턴스마다 지난 프레임의 카메라까지의 거리다.
    double slotDistances_[VirtualShadowCacheSlots] = {};
};

} // namespace sandbox
