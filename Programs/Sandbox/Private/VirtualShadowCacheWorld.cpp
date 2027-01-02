#include "VirtualShadowCacheWorld.h"

#include "MaterialSceneRadiaCommon.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderInstanceSlotFlag.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_cache_world {

using platform::PlatformMath;

constexpr uint32 ObjectCount = VirtualShadowCacheObjects;

struct Shape {
    // 처음 자리와, 한 변 100 cm인 cube에 곱하는 배율이다.
    Vec3d home;
    Vec3d scale;
};

// 해는 +X 쪽 위에 있어 그림자가 카메라 쪽(-X) 바닥에 진다. (220, 0) 둘레에는 산마루 지형이 떠
// 있다.
constexpr Shape Shapes[ObjectCount] = {
    {Vec3d(250.0, 0.0, -10.0), Vec3d(19.0, 16.0, 0.2)},  // Floor
    {Vec3d(-200.0, -255.0, 85.0), Vec3d(0.9, 0.9, 0.9)}, // Box 0
    {Vec3d(-200.0, -85.0, 85.0), Vec3d(0.9, 0.9, 0.9)},  // Box 1(Masked)
    {Vec3d(-200.0, 85.0, 85.0), Vec3d(0.9, 0.9, 0.9)},   // Box 2
    {Vec3d(-200.0, 255.0, 85.0), Vec3d(0.9, 0.9, 0.9)},  // Box 3
    {Vec3d(220.0, -255.0, 85.0), Vec3d(0.9, 0.9, 0.9)},  // Box 4
    {Vec3d(220.0, 255.0, 85.0), Vec3d(0.9, 0.9, 0.9)},   // Box 5
    {Vec3d(750.0, 0.0, 200.0), Vec3d(4.0, 4.0, 4.0)},    // Blocker
    {Vec3d(750.0, 0.0, 200.0), Vec3d(0.9, 0.9, 0.9)},    // Hidden
    {Vec3d(10.0, -170.0, 85.0), Vec3d(1.0, 1.0, 1.0)},   // Polyte
    {Vec3d(10.0, 170.0, 20.0), Vec3d(1.0, 1.0, 1.0)},    // Column
    {Vec3d(450.0, -400.0, 85.0), Vec3d(0.9, 0.9, 0.9)},  // Wave
    {Vec3d(-380.0, 0.0, 40.0), Vec3d(1.0, 1.0, 1.0)},    // Group
};
constexpr uint32 MaskedBox = 1;
constexpr uint32 MovedBox = 2;
constexpr uint32 NextBox = 3;

// 묶음의 인스턴스다. 앞줄 셋은 늘 그리는 거리 안에 있고, 뒷줄 셋은 경계에 걸친다.
constexpr Vec3d SlotHomes[VirtualShadowCacheSlots] = {
    Vec3d(0.0, -300.0, 0.0),     Vec3d(0.0, 0.0, 0.0),     Vec3d(0.0, 300.0, 0.0),
    Vec3d(550.0, -300.0, 160.0), Vec3d(550.0, 0.0, 160.0), Vec3d(550.0, 300.0, 160.0)};
constexpr double SlotScale = 0.4;
constexpr double GroupEndDistance = 1065.0;
// 렌더러가 거리를 재는 점(bounds 원점)과 여기서 재는 점(인스턴스 원점)의 차이보다 넉넉하다.
constexpr double GroupDistanceSlack = 60.0;
// 묶음을 다시 그리게 할 때 거리에 더하는 값이다. 여유 안이라 그리는 자리는 그대로다.
constexpr double GroupDistanceNudge = 0.5;
// 처음 자리에서는 WPO가 켜져 있고 LeaveOffsetRange에서는 꺼진다.
constexpr double OffsetDisableDistance = 2500.0;

const Vec3d CameraHome(-700.0, 0.0, 780.0);
constexpr double CameraPitch = -48.0;
constexpr double CameraFovDegrees = 66.0;
// spot의 구가 화면의 옆 평면 밖으로 온전히 나간다. 바로 뒤를 보면 옆 평면들까지의 거리가 짧아 구가
// 평면에 걸치고, 렌더러는 광원이 보이는 것으로 친다.
constexpr double AwayPitch = 0.0;
constexpr double AwayYaw = 125.0;
constexpr double StepBackDistance = 8000.0;
constexpr double LeaveOffsetDistance = 2500.0;

const Vec3d ToSun(0.55, -0.15, 0.8);
constexpr double SunTilt = 0.001;
// 각반지름의 sin이다. 받는 곳 mask를 쓰지 않을 만큼 크다.
constexpr float WideSunSine = 0.04f;
const Vec3d LampPosition(300.0, -30.0, 420.0);
const Vec3d LampTarget(-60.0, 0.0, 0.0);
// 원점 쪽 광원과 겹치지 않게 옆으로 옮긴다.
const Vec3d SpotPosition(300.0, 60.0, 420.0);
constexpr double LampRadius = 2500.0;
constexpr double SpotRadius = 900.0;
constexpr double SpotOuterDegrees = 62.0;
constexpr double SpotInnerDegrees = 56.0;
// Box 5의 비스듬한 위다. 처음 카메라에서 이만한 반경이면 마지막 mip만 읽고, 그림자가 옅어져 사라질
// 만큼 작지는 않다. 카메라가 다가가면 더는 작지 않다.
const Vec3d SmallLampPosition(240.0, 300.0, 260.0);
constexpr double SmallLampRadius = 300.0;
constexpr float RectHalfSize = 8.0f;
constexpr uint32 Sun = 0;
constexpr uint32 Lamp = 1;
constexpr uint32 Spot = 2;
constexpr uint32 SmallLamp = 3;
static_assert(Spot == VirtualShadowCacheSpotRow && SmallLamp == VirtualShadowCacheSmallLampRow);
// 광원마다 다른 채널이 밝다. 한 광원의 그림자만 틀려도 그 채널이 어긋난다.
constexpr Vec3d SunColor(3.0, 0.3, 0.3);
constexpr Vec3d LampColor(3.0e4, 4.0e5, 3.0e4);
constexpr Vec3d SpotColor(5.0e4, 5.0e4, 6.0e5);
constexpr Vec3d SmallLampColor(8.0e4, 0.0, 8.0e4);

// 머티리얼이 초마다 100 cm 올리므로 많아야 30 cm다.
constexpr uint32 WavePeriod = 30;
constexpr float WaveStep = 0.02f;
constexpr float FrameTime = 1.0f / 60.0f;

constexpr uint64 RandomSeed = 0x5643u;
constexpr uint32 RandomFrames = 200;
constexpr uint32 RandomCycle = 40;
constexpr uint32 RandomRest = 6;
constexpr uint32 MaxRandomChanges = 3;

Vec3d HomeOf(VirtualShadowCacheObject object) noexcept {
    return Shapes[static_cast<usize>(object)].home;
}

// 카메라가 보는 쪽이다.
Vec3d Forward(double pitch, double yaw) noexcept {
    return Rotator<double>(pitch, yaw, 0.0).RotateVector(Vec3d(1.0, 0.0, 0.0));
}

bool IsPolyte(VirtualShadowCacheObject object) noexcept {
    return object == VirtualShadowCacheObject::Blocker ||
           object == VirtualShadowCacheObject::Polyte;
}

// 처음부터 정적 층에 그려야 하는 물체인가다. HZB는 정적 층으로 만드는데, Movable인 물체는 처음
// 100프레임 동안 동적 층에 그려져 뒤의 것을 가리지 못한다.
bool IsPinned(VirtualShadowCacheObject object) noexcept {
    return object == VirtualShadowCacheObject::Blocker ||
           object == VirtualShadowCacheObject::Hidden;
}

bool SameVector(const Vec3d& left, const Vec3d& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

} // namespace virtual_shadow_cache_world

void VirtualShadowCacheChanges::Bind(render::SceneChangeList& changes) const noexcept {
    changes.removes = Span<const render::RenderInstanceId>(removes, removeCount);
    changes.adds = Span<const render::RenderInstanceAdd>(adds, addCount);
    changes.transforms = Span<const render::RenderInstanceTransform>(transforms, transformCount);
    changes.flagUpdates = Span<const render::RenderInstanceFlagsUpdate>(flags, flagCount);
    changes.materialAssignments =
        Span<const render::RenderMaterialAssignment>(materials, materialCount);
    changes.skinPoses = Span<const render::RenderSkinPose>(&pose, poseCount);
    changes.instanceGroupUpdates =
        Span<const render::RenderInstanceGroupUpdate>(&group, groupCount);
    changes.lightAdds = Span<const render::RenderLightAdd>(lightAdds, lightAddCount);
    changes.lightUpdates = Span<const render::RenderLightUpdate>(lightUpdates, lightUpdateCount);
    changes.lightTransforms =
        Span<const render::RenderLightTransform>(lightTransforms, lightTransformCount);
}

VirtualShadowCacheWorld::VirtualShadowCacheWorld(VirtualShadowCachePart part,
                                                 const VirtualShadowCacheAssets& assets) noexcept
    : part_(part), assets_(assets), random_(virtual_shadow_cache_world::RandomSeed) {
    using namespace virtual_shadow_cache_world;
    for (uint32 index = 0; index < ObjectCount; ++index) {
        state_.objects[index].present = IsInPart(static_cast<VirtualShadowCacheObject>(index));
        state_.objects[index].position = Shapes[index].home;
    }

    Object(VirtualShadowCacheObject::Floor).castsShadow = false;
    Box(MaskedBox).alternate = true;
    for (uint32 slot = 0; slot < VirtualShadowCacheSlots; ++slot) {
        state_.slots[slot] = SlotHomes[slot];
    }

    state_.lights[Sun].kind = render::RenderLightKind::Directional;
    state_.lights[Lamp].kind = part == VirtualShadowCachePart::Rigid
                                   ? render::RenderLightKind::Point
                                   : render::RenderLightKind::Rect;
    state_.lights[Spot].kind = render::RenderLightKind::Spot;
    state_.lights[SmallLamp].kind = render::RenderLightKind::Point;
    ResetCamera();
}

uint32 VirtualShadowCacheWorld::StageFrames(VirtualShadowCachePart part, Stage stage) noexcept {
    switch (stage) {
    case Stage::Settle:
    case Stage::RestAfterScript:
    case Stage::RestAfterRandom:
        return 40;
    case Stage::Still:
        return part == VirtualShadowCachePart::Rigid ? 4u : 0u;
    case Stage::Unseen:
        return 32;
    case Stage::Uncover:
    case Stage::StepBack:
    case Stage::ChangeKind:
        return 12;
    case Stage::MoveLights:
        return 20;
    case Stage::RestAndMoveNext:
        return 106;
    case Stage::LeaveOffsetRange:
        return part == VirtualShadowCachePart::Mixed ? 16u : 0u;
    case Stage::Random:
        return virtual_shadow_cache_world::RandomFrames;
    default:
        return 0;
    }
}

bool VirtualShadowCacheWorld::IsInPart(VirtualShadowCacheObject object) const noexcept {
    return part_ == VirtualShadowCachePart::Mixed || object < VirtualShadowCacheObject::Column;
}

bool VirtualShadowCacheWorld::IsFinished() const noexcept {
    return stage_ == Stage::Count;
}

VirtualShadowCacheFrame VirtualShadowCacheWorld::Advance() noexcept {
    using namespace virtual_shadow_cache_world;
    VirtualShadowCacheFrame frame;
    cut_ = frame_ == 0;
    frame.hasEvent = Play(stage_, step_);
    frame.isStill = stage_ == Stage::Still;
    const bool isLastStep = step_ + 1 == StageFrames(part_, stage_);
    frame.checksFresh =
        isLastStep && (stage_ == Stage::RestAfterScript || stage_ == Stage::RestAfterRandom);
    // 경계를 지난 것만으로는 그려 둔 페이지를 버리지 않는다(4.1절). 거리를 조금 바꿔 이 프레임에
    // 다시 그리게 한다. 그러면 모든 프레임을 견줄 수 있다.
    if (CrossesGroupDistance()) {
        state_.widensGroup = !state_.widensGroup;
    }

    frame.looksAway = cameraYaw_ == AwayYaw;

    render::ViewDesc& view = frame.view;
    view = radia_test::MakeRadiaSceneView(VirtualShadowCacheSceneSize);
    view.cameraLocation = cameraLocation_;
    view.cameraRotation = Rotator<double>(cameraPitch_, cameraYaw_, 0.0);
    view.horizontalFov = math::DegreesToRadians(CameraFovDegrees);
    view.renderPath = render::RenderPath::Deferred;
    view.frameIndex = frame_;
    view.cut = cut_;
    // 물결이 오르내린다. 시간이 계속 늘면 상자가 장면 밖으로 올라간다.
    const uint32 phase = frame_ % WavePeriod;
    view.time = static_cast<float>(math::Min(phase, WavePeriod - phase)) * WaveStep;
    view.realTime = static_cast<float>(frame_) * FrameTime;
    view.deltaTime = FrameTime;
    view.realDeltaTime = FrameTime;

    ++frame_;
    ++step_;
    while (stage_ != Stage::Count && step_ >= StageFrames(part_, stage_)) {
        stage_ = static_cast<Stage>(static_cast<uint32>(stage_) + 1);
        step_ = 0;
    }

    return frame;
}

bool VirtualShadowCacheWorld::Play(Stage stage, uint32 step) noexcept {
    using namespace virtual_shadow_cache_world;
    switch (stage) {
    case Stage::Unseen: {
        // 처음은 광원의 페이지가 남는 동안(10프레임) 돌아오고, 다음은 버려진 뒤에 돌아온다.
        constexpr uint32 ShortAbsence = 6;
        constexpr uint32 SecondAbsence = 12;
        constexpr uint32 LongAbsence = 15;
        const bool leaves = step == 0 || step == SecondAbsence;
        if (leaves) {
            MoveCamera(CameraHome, AwayPitch, AwayYaw);
        } else if (step == ShortAbsence || step == SecondAbsence + LongAbsence) {
            ResetCamera();
        } else if (step == 3 || step == SecondAbsence + 3) {
            Box(step == 3 ? MovedBox : NextBox).position += Vec3d(-70.0, 60.0, 30.0);
        } else {
            return false;
        }

        return true;
    }

    case Stage::Uncover: {
        // 막던 것이 사라진 프레임에 뒤의 것이 바로 그려져야 한다. 지난 HZB로는 아직 가려져 있다.
        ObjectState& blocker = Object(VirtualShadowCacheObject::Blocker);
        if (step == 0) {
            blocker.present = false;
        } else if (step == 4) {
            blocker.present = true;
            ++blocker.generation;
        } else if (step == 8) {
            Object(VirtualShadowCacheObject::Hidden).position += Vec3d(20.0, -30.0, 10.0);
        } else {
            return false;
        }

        return true;
    }

    case Stage::StepBack:
        if (step == 0) {
            // 여기서도 뒤의 상자가 드러난다.
            Object(VirtualShadowCacheObject::Blocker).position += Vec3d(-60.0, 260.0, 0.0);
        } else if (step == 1) {
            MoveCamera(CameraHome - Forward(CameraPitch, 0.0) * StepBackDistance, CameraPitch, 0.0);
        } else if (step == 7) {
            ResetCamera();
        } else {
            return false;
        }

        return true;
    case Stage::ChangeKind:
        if (step == 0) {
            state_.lights[Lamp].kind = render::RenderLightKind::Spot;
        } else if (step == 6) {
            state_.lights[Lamp].kind = part_ == VirtualShadowCachePart::Rigid
                                           ? render::RenderLightKind::Point
                                           : render::RenderLightKind::Rect;
        } else {
            return false;
        }

        return true;
    case Stage::MoveLights:
        if (step < 12) {
            for (LightState& light : state_.lights) {
                light.offset += Vec3d(-5.0, 6.0, 2.0);
            }
        } else if (step == 14) {
            Box(0).position += Vec3d(40.0, 50.0, 20.0);
        } else {
            return false;
        }

        return true;
    case Stage::RestAndMoveNext:
        if (step == 0) {
            Box(4).position += Vec3d(-60.0, -40.0, 30.0);
        } else if (step == 40) {
            // 작은 광원의 그림자는 다음 프레임에 따라온다.
            Box(5).position += Vec3d(-30.0, 40.0, -20.0);
        } else if (step == 102) {
            // 100프레임을 쉰 상자는 정적 층으로 돌아갔다. 옆의 것을 옮긴다.
            Box(0).position += Vec3d(-30.0, -60.0, 0.0);
        } else {
            return false;
        }

        return true;
    case Stage::LeaveOffsetRange:
        if (step == 0) {
            MoveCamera(CameraHome - Forward(CameraPitch, 0.0) * LeaveOffsetDistance, CameraPitch,
                       0.0);
        } else if (step == 5) {
            Object(VirtualShadowCacheObject::Wave).present = false;
        } else if (step == 10) {
            ResetCamera();
        } else if (step == 12) {
            ObjectState& wave = Object(VirtualShadowCacheObject::Wave);
            wave.present = true;
            ++wave.generation;
        } else {
            return false;
        }

        return true;
    case Stage::Random:
        return PlayRandom(step);
    default:
        return false;
    }
}

bool VirtualShadowCacheWorld::PlayRandom(uint32 step) noexcept {
    using namespace virtual_shadow_cache_world;
    if (step % RandomCycle >= RandomCycle - RandomRest) {
        return false;
    }

    if (step % RandomCycle == 0) {
        // 지우고 숨긴 것을 되돌린다. 그대로 두면 물체의 반이 없는 채로 끝까지 간다.
        for (uint32 index = 0; index < VirtualShadowCacheObjects; ++index) {
            ObjectState& object = state_.objects[index];
            if (!object.present && IsInPart(static_cast<VirtualShadowCacheObject>(index))) {
                object.present = true;
                ++object.generation;
            }

            object.visible = true;
            object.castsShadow = index != static_cast<uint32>(VirtualShadowCacheObject::Floor);
        }

        return true;
    }

    const uint32 count = random_.NextUInt32Below(MaxRandomChanges + 1);
    for (uint32 index = 0; index < count; ++index) {
        PlayRandomChange();
    }

    return count > 0;
}

void VirtualShadowCacheWorld::PlayRandomChange() noexcept {
    using namespace virtual_shadow_cache_world;
    constexpr uint32 ChangeKinds = 10;
    switch (random_.NextUInt32Below(ChangeKinds)) {
    case 0: {
        const VirtualShadowCacheObject object = PickObject();
        ObjectState& moved = Object(object);
        moved.position = HomeOf(object) + Spread(Vec3d(70.0, 70.0, 25.0));
        moved.yaw = Spread(180.0);
        break;
    }

    case 1: {
        ObjectState& object = Object(PickObject());
        if (!object.present) {
            // 지웠다 더한 것은 새 물체다.
            ++object.generation;
        }

        object.present = !object.present;
        break;
    }

    case 2: {
        ObjectState& object = Object(PickObject());
        object.visible = !object.visible;
        break;
    }

    case 3: {
        ObjectState& object = Object(PickObject());
        object.castsShadow = !object.castsShadow;
        break;
    }

    case 4: {
        ObjectState& box = Box(random_.NextUInt32Below(VirtualShadowCacheBoxes));
        box.alternate = !box.alternate;
        break;
    }

    case 5:
        state_.bend = Spread(1.0);
        break;
    case 6: {
        const uint32 slot = random_.NextUInt32Below(VirtualShadowCacheSlots);
        state_.slots[slot] = SlotHomes[slot] + Spread(Vec3d(60.0, 60.0, 20.0));
        break;
    }

    case 7: {
        LightState& light = state_.lights[random_.NextUInt32Below(VirtualShadowCacheLights)];
        light.offset = Spread(Vec3d(60.0, 60.0, 30.0));
        break;
    }

    case 8:
        // 이어지는 움직임이다.
        cameraLocation_ += Spread(Vec3d(40.0, 40.0, 25.0));
        cameraYaw_ += Spread(3.0);
        break;
    default: {
        constexpr uint32 PlaceCount = 4;
        constexpr Vec3d Places[PlaceCount] = {
            Vec3d(-700.0, 0.0, 780.0), Vec3d(-900.0, 150.0, 900.0), Vec3d(-520.0, -160.0, 640.0),
            Vec3d(-1700.0, 0.0, 1900.0)};
        const Vec3d place = Places[random_.NextUInt32Below(PlaceCount)];
        MoveCamera(place, CameraPitch, Spread(8.0));
        break;
    }
    }
}

void VirtualShadowCacheWorld::ResetCamera() noexcept {
    using namespace virtual_shadow_cache_world;
    MoveCamera(CameraHome, CameraPitch, 0.0);
}

void VirtualShadowCacheWorld::MoveCamera(const Vec3d& location, double pitch, double yaw) noexcept {
    cameraLocation_ = location;
    cameraPitch_ = pitch;
    cameraYaw_ = yaw;
    cut_ = true;
}

double VirtualShadowCacheWorld::Spread(double range) noexcept {
    return static_cast<double>(random_.NextFloatInRange(-1.0f, 1.0f)) * range;
}

Vec3d VirtualShadowCacheWorld::Spread(const Vec3d& range) noexcept {
    // 인자의 계산 차례는 정해져 있지 않다. 하나씩 뽑는다.
    const double x = Spread(range.x);
    const double y = Spread(range.y);
    const double z = Spread(range.z);
    return Vec3d(x, y, z);
}

VirtualShadowCacheObject VirtualShadowCacheWorld::PickObject() noexcept {
    constexpr uint32 First = static_cast<uint32>(VirtualShadowCacheObject::FirstBox);
    const uint32 end = part_ == VirtualShadowCachePart::Mixed
                           ? VirtualShadowCacheObjects
                           : static_cast<uint32>(VirtualShadowCacheObject::Column);
    return static_cast<VirtualShadowCacheObject>(First + random_.NextUInt32Below(end - First));
}

bool VirtualShadowCacheWorld::CrossesGroupDistance() noexcept {
    using namespace virtual_shadow_cache_world;
    if (part_ != VirtualShadowCachePart::Mixed) {
        return false;
    }

    const Mat4d toWorld = TransformOf(state_, VirtualShadowCacheObject::Group);
    bool crosses = false;
    for (uint32 slot = 0; slot < VirtualShadowCacheSlots; ++slot) {
        const double distance =
            (toWorld.TransformPoint(state_.slots[slot]) - cameraLocation_).Length();
        const double before = slotDistances_[slot];
        const bool staysInside =
            math::Max(distance, before) < GroupEndDistance - GroupDistanceSlack;
        const bool staysOutside =
            math::Min(distance, before) > GroupEndDistance + GroupDistanceSlack;
        crosses = crosses || (distance != before && !staysInside && !staysOutside);
        slotDistances_[slot] = distance;
    }

    // 첫 프레임에는 앞의 거리가 없다.
    return crosses && frame_ > 0;
}

Mat4d VirtualShadowCacheWorld::TransformOf(const State& state,
                                           VirtualShadowCacheObject object) const noexcept {
    using namespace virtual_shadow_cache_world;
    const usize index = static_cast<usize>(object);
    const ObjectState& source = state.objects[index];
    Vec3d scale = Shapes[index].scale;
    if (IsPolyte(object)) {
        scale = scale * assets_.polyteScale;
    }

    return Mat4d::Scale(scale) *
           MakeRotation(Rotator<double>(0.0, source.yaw, 0.0).ToQuaternion()) *
           Mat4d::Translation(source.position);
}

render::RenderMaterialId
VirtualShadowCacheWorld::MaterialOf(const State& state,
                                    VirtualShadowCacheObject object) const noexcept {
    switch (object) {
    case VirtualShadowCacheObject::Blocker:
    case VirtualShadowCacheObject::Polyte:
    case VirtualShadowCacheObject::Column:
    case VirtualShadowCacheObject::Group:
        // 시험 머티리얼에는 그 정점 입력이 없다. 엔진 기본으로 그린다.
        return {};
    case VirtualShadowCacheObject::Wave:
        return assets_.wave;
    default:
        return state.objects[static_cast<usize>(object)].alternate ? assets_.masked : assets_.lit;
    }
}

render::RenderInstanceDesc
VirtualShadowCacheWorld::DescOf(const State& state,
                                VirtualShadowCacheObject object) const noexcept {
    using namespace virtual_shadow_cache_world;
    const ObjectState& source = state.objects[static_cast<usize>(object)];
    render::RenderInstanceDesc desc;
    desc.mesh = assets_.cube;
    desc.localToWorld = TransformOf(state, object);
    desc.actorWorldPosition = source.position;
    desc.flags = (IsPinned(object) ? 0u : render::RenderInstanceMovable) |
                 (source.visible ? render::RenderInstanceVisible : 0u) |
                 (source.castsShadow ? render::RenderInstanceCastShadow : 0u);
    switch (object) {
    case VirtualShadowCacheObject::Blocker:
    case VirtualShadowCacheObject::Polyte:
        desc.mesh = assets_.polyte;
        break;
    case VirtualShadowCacheObject::Column:
        desc.kind = render::RenderInstanceKind::SkinnedMesh;
        desc.mesh = assets_.column;
        break;
    case VirtualShadowCacheObject::Wave:
        desc.mesh = assets_.offsetCube;
        desc.worldPositionOffsetDisableDistance = OffsetDisableDistance;
        break;
    case VirtualShadowCacheObject::Group:
        desc.kind = render::RenderInstanceKind::InstancedStaticMesh;
        break;
    default:
        break;
    }

    return desc;
}

render::RenderLightDesc VirtualShadowCacheWorld::LightOf(const State& state,
                                                         uint32 light) const noexcept {
    using namespace virtual_shadow_cache_world;
    const LightState& source = state.lights[light];
    render::RenderLightDesc desc;
    desc.kind = source.kind;
    desc.castShadows = true;
    desc.rayShadow = render::RenderRayShadowMode::Disabled;
    if (light == Sun) {
        desc.direction = (ToSun + source.offset * SunTilt).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        desc.tangent = radia_test::RadiaLightTangent(desc.direction);
        desc.color = SunColor;
        desc.sourceRadius = part_ == VirtualShadowCachePart::Rigid ? WideSunSine : 0.0f;
        return desc;
    }

    if (light == SmallLamp) {
        desc.color = SmallLampColor;
        desc.attenuationRadius = SmallLampRadius;
        desc.position = SmallLampPosition + source.offset;
        desc.castShadows = part_ == VirtualShadowCachePart::Rigid;
        return desc;
    }

    desc.color = light == Lamp ? LampColor : SpotColor;
    desc.attenuationRadius = light == Lamp ? LampRadius : SpotRadius;
    desc.position = (light == Lamp ? LampPosition : SpotPosition) + source.offset;
    if (desc.kind == render::RenderLightKind::Point) {
        return desc;
    }

    desc.direction = (desc.position - LampTarget).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    desc.tangent = radia_test::RadiaLightTangent(desc.direction);
    if (desc.kind == render::RenderLightKind::Spot) {
        const double outer = PlatformMath::Cos(math::DegreesToRadians(SpotOuterDegrees));
        const double inner = PlatformMath::Cos(math::DegreesToRadians(SpotInnerDegrees));
        desc.cosOuterCone = static_cast<float>(outer);
        desc.invCosConeDifference = static_cast<float>(1.0 / (inner - outer));
    } else {
        desc.sourceRadius = RectHalfSize;
        desc.sourceLength = RectHalfSize;
    }

    return desc;
}

void VirtualShadowCacheWorld::CollectChanges(VirtualShadowCacheChanges& out) noexcept {
    Collect(hasSent_ ? &sent_ : nullptr, out);
    sent_ = state_;
    hasSent_ = true;
}

void VirtualShadowCacheWorld::CollectScene(VirtualShadowCacheChanges& out) const noexcept {
    Collect(nullptr, out);
}

void VirtualShadowCacheWorld::Collect(const State* before,
                                      VirtualShadowCacheChanges& out) const noexcept {
    for (uint32 index = 0; index < VirtualShadowCacheObjects; ++index) {
        const VirtualShadowCacheObject object = static_cast<VirtualShadowCacheObject>(index);
        const ObjectState& now = state_.objects[index];
        const ObjectState* const old =
            before != nullptr && before->objects[index].present ? &before->objects[index] : nullptr;
        const render::RenderInstanceId id{SlotHandle{index, now.generation}};
        const bool isSame = old != nullptr && now.present && old->generation == now.generation;
        if (old != nullptr && !isSame) {
            out.removes[out.removeCount++] =
                render::RenderInstanceId{SlotHandle{index, old->generation}};
        }

        if (!now.present) {
            continue;
        }

        const render::RenderInstanceDesc desc = DescOf(state_, object);
        const render::RenderMaterialId material = MaterialOf(state_, object);
        if (!isSame) {
            for (render::RenderMaterialId& section : out.sections[index]) {
                section = material;
            }

            render::RenderInstanceAdd& add = out.adds[out.addCount++];
            add.id = id;
            add.desc = desc;
            add.desc.sectionMaterials = Span<const render::RenderMaterialId>(
                out.sections[index],
                virtual_shadow_cache_world::IsPolyte(object) ? assets_.polyteSections : 1u);
            continue;
        }

        if (!virtual_shadow_cache_world::SameVector(old->position, now.position) ||
            old->yaw != now.yaw) {
            out.transforms[out.transformCount++] = {id, desc.localToWorld, desc.actorWorldPosition,
                                                    false};
        }

        if (old->visible != now.visible || old->castsShadow != now.castsShadow) {
            out.flags[out.flagCount++] = {id, desc.flags};
        }

        if (old->alternate != now.alternate) {
            out.materials[out.materialCount++] = {id, 0, material};
        }
    }

    const usize column = static_cast<usize>(VirtualShadowCacheObject::Column);
    const ObjectState& skinned = state_.objects[column];
    const bool isNew = before == nullptr || !before->objects[column].present ||
                       before->objects[column].generation != skinned.generation;
    if (skinned.present && (isNew || before->bend != state_.bend)) {
        SkinnedScenePose(state_.bend, out.bones);
        out.pose.id =
            render::RenderInstanceId{SlotHandle{static_cast<uint32>(column), skinned.generation}};
        out.pose.bones = out.bones;
        out.pose.teleport = isNew;
        out.poseCount = 1;
    }

    CollectGroup(before, out);
    CollectLights(before, out);
}

void VirtualShadowCacheWorld::CollectGroup(const State* before,
                                           VirtualShadowCacheChanges& out) const noexcept {
    using namespace virtual_shadow_cache_world;
    const usize index = static_cast<usize>(VirtualShadowCacheObject::Group);
    const ObjectState& group = state_.objects[index];
    if (!group.present) {
        return;
    }

    const bool isNew = before == nullptr || !before->objects[index].present ||
                       before->objects[index].generation != group.generation;
    uint32 count = 0;
    for (uint32 slot = 0; slot < VirtualShadowCacheSlots; ++slot) {
        const Vec3d& position = state_.slots[slot];
        if (!isNew && SameVector(before->slots[slot], position)) {
            continue;
        }

        out.slots[count] = slot;
        out.slotGenerations[count] = 1;
        out.slotFlags[count] =
            isNew ? static_cast<uint8>(render::RenderInstanceSlotReset) : uint8{0};
        const double translation[3] = {position.x, position.y, position.z};
        render::RenderInstanceMatrix& matrix = out.slotTransforms[count];
        for (uint32 column = 0; column < 3; ++column) {
            for (uint32 row = 0; row < 3; ++row) {
                matrix.columns[column][row] = row == column ? static_cast<float>(SlotScale) : 0.0f;
            }

            matrix.columns[column][3] = static_cast<float>(translation[column]);
        }

        ++count;
    }

    if (count == 0 && before->widensGroup == state_.widensGroup) {
        return;
    }

    render::RenderInstanceGroupUpdate& update = out.group;
    update.id = render::RenderInstanceId{SlotHandle{static_cast<uint32>(index), group.generation}};
    update.values.slotCount = VirtualShadowCacheSlots;
    update.values.fadeEndDistance =
        static_cast<float>(GroupEndDistance + (state_.widensGroup ? GroupDistanceNudge : 0.0));
    update.transformSlots = Span<const uint32>(out.slots, count);
    update.transforms = Span<const render::RenderInstanceMatrix>(out.slotTransforms, count);
    update.transformFlags = Span<const uint8>(out.slotFlags, count);
    update.generations = Span<const uint32>(out.slotGenerations, count);
    if (isNew) {
        update.randomSlots = Span<const uint32>(out.slots, count);
        update.randoms = Span<const float>(out.slotRandoms, count);
    }

    out.groupCount = 1;
}

void VirtualShadowCacheWorld::CollectLights(const State* before,
                                            VirtualShadowCacheChanges& out) const noexcept {
    using namespace virtual_shadow_cache_world;
    for (uint32 light = 0; light < VirtualShadowCacheLights; ++light) {
        const render::RenderLightId id{SlotHandle{light, 1}};
        const render::RenderLightDesc desc = LightOf(state_, light);
        if (before == nullptr) {
            out.lightAdds[out.lightAddCount++] = {id, desc};
        } else if (before->lights[light].kind != state_.lights[light].kind) {
            out.lightUpdates[out.lightUpdateCount++] = {id, desc};
        } else if (!SameVector(before->lights[light].offset, state_.lights[light].offset)) {
            out.lightTransforms[out.lightTransformCount++] = {id, desc.position, desc.direction,
                                                              desc.tangent};
        }
    }
}

} // namespace sandbox
