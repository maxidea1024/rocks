#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigChildMotion.h>
#include <ControlRig/RigControlSettings.h>
#include <ControlRig/RigControlShape.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigElementRef.h>
#include <ControlRig/RigModuleElementKey.h>
#include <ControlRig/RigParentChange.h>
#include <ControlRig/RigParentWeight.h>
#include <ControlRig/RigPoseKind.h>
#include <ControlRig/RigSpace.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueType.h>
#include <ControlRig/RigValueView.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

struct RigParentBlend;

// rig의 요소(본, 피벗, 컨트롤, 커브)와 그 자세다(Docs/Design/ControlRig 2장, UE URigHierarchy).
//
// 요소는 0부터의 번호로 부른다. 더하고 빼는 일은 RigHierarchyBuilder가 하고, 그때마다
// TopologyVersion이 오른다. 그 밖에는 번호가 바뀌지 않는다. 번호가 범위 밖이면
// 멈춘다(ROCKS_ASSERT).
//
// 변환은 Initial과 Current 두 벌이고 벌마다 local과 global이 있다. 쓴 쪽이 원본이고 짝은 읽을 때
// 구한다. 그래서 읽는 함수도 안의 값을 고친다: 한 객체는 한 번에 한 스레드만 쓴다.
//
//   RigHierarchy hierarchy(allocator);
//   {
//       RigHierarchyBuilder builder(hierarchy);
//       auto arm = builder.AddBone(armName, RigHierarchy::NoElement, armLocal);
//       auto hand = builder.AddControl(handName, arm.Value(), settings, offset);
//   }
//   hierarchy.SetTransform(hand, reach, RigSpace::Global);
//   const Transform3d local = hierarchy.Transform(hand, RigSpace::Local);
class ROCKS_CONTROLRIG_API RigHierarchy {
public:
    static constexpr uint32 NoElement = NumericLimits<uint32>::Max();
    static constexpr uint32 MaxElements = 65535;
    static constexpr uint32 MaxParents = 255;
    static constexpr uint32 NoModule = NumericLimits<uint32>::Max();
    static constexpr uint32 MaxModules = 256;

    explicit RigHierarchy(Allocator& allocator) noexcept;
    // 옮겨 간 other는 빈 계층이다. 대입하면 TopologyVersion이 두 객체의 앞 값과 다르다.
    RigHierarchy(RigHierarchy&& other) noexcept;
    RigHierarchy& operator=(RigHierarchy&& other) noexcept;

    Allocator& GetAllocator() const noexcept {
        return elements_.GetAllocator();
    }

    // source와 같게 한다. 자리가 남아 있으면 할당하지 않는다. 오류: OutOfMemory(앞의 내용이
    // 남는다).
    Result<void> CopyFrom(const RigHierarchy& source) noexcept;

    // --- 요소 ---

    uint32 ElementCount() const noexcept {
        return static_cast<uint32>(elements_.Size());
    }

    // 요소를 더하거나 빼면 오른다. 번호를 기억한 쪽은 이 값이 바뀌면 다시 찾는다.
    uint32 TopologyVersion() const noexcept {
        return topologyVersion_;
    }

    const RigElementKey& Key(uint32 element) const noexcept {
        return elements_[element].key;
    }

    RigElementKind Kind(uint32 element) const noexcept {
        return elements_[element].key.kind;
    }

    // 없으면 NoElement다.
    uint32 Find(const RigElementKey& key) const noexcept;

    // --- 모듈 --- 조립 rig의 모듈이 요소를 나눠 갖는다(18.3절). 보통 rig에는 모듈이 없다.

    uint32 ModuleCount() const noexcept {
        return static_cast<uint32>(modules_.Size());
    }

    Name ModuleName(uint32 module) const noexcept {
        return modules_[module].name;
    }

    // 뿌리 모듈이면 NoModule이다.
    uint32 ParentModule(uint32 module) const noexcept {
        return modules_[module].parent;
    }

    // 없으면 NoModule이다.
    uint32 FindModule(Name name) const noexcept;

    // 요소를 가진 모듈이다. 조립 rig 자신이나 메시의 것이면 NoModule이다.
    uint32 ModuleOf(uint32 element) const noexcept {
        return elements_[element].module;
    }

    // 모듈의 이름을 뗀 이름이다. 모듈의 것이 아니면 Key의 이름과 같다.
    Name ShortName(uint32 element) const noexcept {
        const Element& entry = elements_[element];
        return entry.module == NoModule ? entry.key.name : entry.shortName;
    }

    // module의 그래프에 적은 키가 가리키는 요소다. 그 모듈의 짧은 이름을 먼저 보고 전체 이름을
    // 본다. 없으면 NoElement다. module이 NoModule이면 Find와 같다.
    uint32 FindFrom(uint32 module, const RigElementKey& key) const noexcept;

    // element를 어느 모듈에서나 가리키는 값이다. 요소를 내는 노드가 쓴다.
    RigElementRef Reference(uint32 element) const noexcept {
        return RigElementRef{elements_[element].key, element, NoModule};
    }

    // FindFrom(module, key)가 element인지를 찾지 않고 안다. 거짓이면 모르는 것이니 찾는다.
    // element는 범위 밖이어도 된다.
    bool IsKnownAs(uint32 element, uint32 module, const RigElementKey& key) const noexcept {
        if (element >= elements_.Size()) {
            return false;
        }

        const Element& entry = elements_[element];
        if (entry.key == key) {
            return module == NoModule || !entry.hasShortNamesake;
        }

        return module != NoModule && entry.module == module && entry.key.kind == key.kind &&
               entry.shortName == key.name;
    }

    // --- 변환 ---

    // 커브가 아닌 요소에만 쓴다.
    Transform3d Transform(uint32 element, RigSpace space,
                          RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 컨트롤은 종류에 없는 성분을 버리고 제한으로 자른다. 거짓이면 아무것도 바꾸지 않았다: 변환이
    // 유한하지 않거나 회전의 길이가 0이거나 커브다.
    bool SetTransform(uint32 element, const Transform3d& value, RigSpace space,
                      RigPoseKind pose = RigPoseKind::Current,
                      RigChildMotion children = RigChildMotion::Follow) noexcept;

    // 부모 기준의 변환이다. 컨트롤이면 값에 오프셋을 더한 것이고, 그 밖에는 Local과 같다.
    Transform3d PlacedLocal(uint32 element, RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 컨트롤의 값은 그대로 두고, 놓인 자리가 value가 되는 오프셋을 쓴다. Local이면 PlacedLocal이
    // value가 되고 Global이면 global이 value가 된다. 컨트롤을 손목에 놓을 때 쓴다. 값이나 부모의
    // 크기가 0인 축은 앞 오프셋의 것이다. 거짓이면 바꾸지 않았다: 유한하지 않거나 회전의 길이가
    // 0이다.
    bool PlaceControl(uint32 element, const Transform3d& value, RigSpace space,
                      RigPoseKind pose = RigPoseKind::Current,
                      RigChildMotion children = RigChildMotion::Follow) noexcept;

    // 모든 요소의 지금 자세와 부모 가중을 Initial과 같게 한다. 커브는 지운다.
    void ResetToInitial() noexcept;

    // kind의 요소만 Initial의 local과 부모 가중으로 되돌린다. 다른 요소는 local을 지키고 따라간다.
    // 거짓이면 부모 가중은 지금 것을 두었다: 되돌리면 다른 종류의 요소와 서로를 따르게 된다.
    bool ResetToInitial(RigElementKind kind) noexcept;

    // 지금 자세와 부모 가중을 Initial로 삼는다. 만들기 이벤트의 끝에는 쓰지 않는다: 거기서는
    // ResetToInitial로 지금 자세를 Initial에 맞춘다(4.2절).
    void StoreAsInitial() noexcept;

    // --- 부모 ---

    uint32 ParentCount(uint32 element) const noexcept {
        return elements_[element].parentCount;
    }

    // index번째 부모다. 더한 차례다.
    uint32 Parent(uint32 element, uint32 index) const noexcept;
    RigParentWeight ParentWeight(uint32 element, uint32 index,
                                 RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 실제로 따르는 첫 부모다. 없으면 NoElement다.
    uint32 FirstParent(uint32 element, RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 따르는 자식을 더한 차례로 out에 담는다. out의 앞 내용은 지운다. 오류: OutOfMemory.
    Result<void> GatherChildren(uint32 element, Array<uint32>& out,
                                RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // element를 따르는 요소를 가까운 것부터 out에 담고 그 수를 돌려준다. isRecursive가 거짓이면
    // 바로 따르는 것만 담는다. 부모 여럿을 거쳐 닿아도 처음 닿은 자리에 한 번만 든다. 할당하지
    // 않는다. out의 크기는 ElementCount() - 1 이상이어야 한다.
    uint32 CollectFollowers(uint32 element, bool isRecursive, Span<uint32> out,
                            RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 따르는 부모들을 섞은 global이다. 부모가 없으면 항등이다. 커브가 아닌 요소에만 쓴다.
    Transform3d ParentTransform(uint32 element,
                                RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // element가 other를 직접 또는 거쳐서 따르거나 둘이 같으면 참이다. 가중이 0인 부모는 보지
    // 않는다.
    bool DependsOn(uint32 element, uint32 other,
                   RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 부모를 바꿀 수 있는지다. 피벗과 컨트롤만 되고 채널은 안 된다.
    bool AllowsParentChange(uint32 element) const noexcept;
    // 다른 요소가 따를 수 있는지다. 커브와 채널은 자리가 없다.
    bool AllowsChildren(uint32 element) const noexcept;

    // 따르는 부모가 늘 자식보다 작은 차례다. 요소마다 다르다. 여러 요소의 global을 쓸 때 이 차례로
    // 써야 부모를 쓰면서 이미 쓴 자식이 움직이지 않는다. 부모나 요소가 바뀐 뒤 처음 부를 때 모두
    // 다시 센다.
    uint32 ParentRank(uint32 element, RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 지금까지 훑은 요소와 부모의 수다. 늘기만 한다. 실행기가 노드를 부르기 전후의 차이로 일의 양을
    // 센다. 예: 긴 사슬의 뿌리를 움직이면 사슬의 길이만큼 는다.
    uint64 VisitedCount() const noexcept {
        return visitedCount_;
    }

    // 이미 있는 부모의 가중을 바꾼다. 오류: InvalidArgument(피벗이나 컨트롤이 아님, 채널, 목록에
    // 없는 부모, 유한하지 않은 가중), CycleDetected. 실패하면 바뀐 것이 없다.
    Result<void> SetParentWeight(uint32 element, uint32 parent, const RigParentWeight& weight,
                                 RigParentChange change = RigParentChange::KeepGlobal,
                                 RigPoseKind pose = RigPoseKind::Current) noexcept;

    // 부모 모두의 가중을 한꺼번에 바꾼다. weights는 부모 목록과 같은 차례이고 수가 같아야 한다.
    // 오류는 SetParentWeight와 같다.
    Result<void> SetParentWeights(uint32 element, Span<const RigParentWeight> weights,
                                  RigParentChange change = RigParentChange::KeepGlobal,
                                  RigPoseKind pose = RigPoseKind::Current) noexcept;

    // parents를 weights만큼 따르게 한다. 적지 않은 부모의 가중은 0이 되고, 목록에 없던 부모는
    // 더한다. 같은 부모가 두 번 있으면 뒤의 것이다. 두 배열의 수는 같아야 한다. 오류는
    // SwitchParent와 같다. 자기 자신은 가중과 관계없이 CycleDetected다. 실패하면 바뀐 것이 없다.
    Result<void> SetParents(uint32 element, Span<const uint32> parents,
                            Span<const RigParentWeight> weights,
                            RigParentChange change = RigParentChange::KeepGlobal,
                            RigPoseKind pose = RigPoseKind::Current) noexcept;

    // parent 하나만 따르게 한다. NoElement면 rig의 원점을 따른다. 목록에 없던 부모는 더한다. 오류:
    // SetParentWeight와 같고, 커브나 채널인 부모는 InvalidArgument, 부모가 MaxParents를 넘으면
    // CapacityExceeded, OutOfMemory.
    Result<void> SwitchParent(uint32 element, uint32 parent,
                              RigParentChange change = RigParentChange::KeepGlobal,
                              RigPoseKind pose = RigPoseKind::Current) noexcept;

    // --- 컨트롤 --- 컨트롤에만 쓴다.

    const RigControlSettings& ControlSettings(uint32 element) const noexcept {
        return ControlOf(element).settings;
    }

    // 자리가 없고 값만 있는 컨트롤인지다(RigControlRole::Channel). 컨트롤이 아니면 거짓이다.
    bool IsChannel(uint32 element) const noexcept;

    // 제한과 모양을 바꾼다. 지금 값과 Initial을 새 제한으로 자른다. 거짓이면 바꾸지 않았다: 종류,
    // 쓰임, 축, 회전 차례가 다르거나 값이 유한하지 않다.
    bool SetControlSettings(uint32 element, const RigControlSettings& settings) noexcept;

    // 모양만 바꾼다. 값을 자르지 않는다. 거짓이면 바꾸지 않았다: 모양의 변환이 유한하지 않다.
    bool SetControlShape(uint32 element, const RigControlShape& shape) noexcept;

    RigControlValue ControlValue(uint32 element,
                                 RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // SetTransform과 같고, 회전을 내는 각도 가운데 지금 각도가 아니라 angles에 가장 가까운 것을
    // 기억한다. 담아 둔 자세를 되돌릴 때 370°가 10°가 되지 않게 한다. 거짓이면 바꾸지 않았다:
    // SetTransform이 거짓일 때와, angles가 유한하지 않을 때다. 지금과 같은 변환이어도 종류와
    // 제한으로 자른다. 부모가 옮겨질 때 제자리에 남은 컨트롤은 그때 자기 축으로 돌아간다.
    bool SetControlTransform(uint32 element, const Transform3d& value, RigSpace space,
                             const Rotator<double>& angles, RigPoseKind pose = RigPoseKind::Current,
                             RigChildMotion children = RigChildMotion::Follow) noexcept;

    // 제한으로 자른 값을 쓴다. 각도는 적은 대로 기억한다(370°는 370°다). 거짓이면 바꾸지 않았다:
    // 쓰는 수가 유한하지 않다.
    bool SetControlValue(uint32 element, const RigControlValue& value,
                         RigPoseKind pose = RigPoseKind::Current,
                         RigChildMotion children = RigChildMotion::Follow) noexcept;

    // 값이 0일 때의 자리다. 부모 기준이거나 rig 기준이다.
    Transform3d ControlOffset(uint32 element, RigSpace space = RigSpace::Local,
                              RigPoseKind pose = RigPoseKind::Current) const noexcept;

    // 값은 그대로이고 컨트롤의 global이 바뀐다. 거짓이면 바꾸지 않았다: 유한하지 않은 변환이다.
    bool SetControlOffset(uint32 element, const Transform3d& value,
                          RigSpace space = RigSpace::Local, RigPoseKind pose = RigPoseKind::Current,
                          RigChildMotion children = RigChildMotion::Follow) noexcept;

    // --- 커브 --- 커브에만 쓴다.

    // 값이 없으면 0이다.
    double CurveValue(uint32 element) const noexcept;
    bool HasCurveValue(uint32 element) const noexcept;
    // 거짓이면 바꾸지 않았다: 유한하지 않다.
    bool SetCurveValue(uint32 element, double value) noexcept;
    void ClearCurveValue(uint32 element) noexcept;

    // --- 태그 --- 단 차례를 지킨다. 모듈마다 따로 단다. module은 단 모듈이다(18.9절).

    uint32 TagCount(uint32 element, uint32 module = NoModule) const noexcept;
    // 단 차례로 out에 담는다. out의 크기는 TagCount(element, module) 이상이어야 한다.
    void CopyTags(uint32 element, Span<Name> out, uint32 module = NoModule) const noexcept;
    bool HasTag(uint32 element, Name tag, uint32 module = NoModule) const noexcept;
    // 이미 있으면 그대로 성공한다. 오류: InvalidArgument(빈 이름), OutOfMemory.
    Result<void> AddTag(uint32 element, Name tag, uint32 module = NoModule) noexcept;
    // 있던 태그를 지웠으면 참이다.
    bool RemoveTag(uint32 element, Name tag, uint32 module = NoModule) noexcept;

    // --- 메타데이터 --- 요소마다 이름과 값이나 배열을 단다. 자세가 아니므로 ResetToInitial이
    // 지우지 않는다. 태그처럼 모듈마다 따로 단다. 이름이 같아도 단 모듈이 다르면 다른 것이다.

    // 거짓이면 그 이름이 없고 value는 그대로다. value는 이 계층의 어느 요소든 메타데이터를
    // 더하거나 빼거나 타입을 바꾸기 전까지 유효하다.
    //
    // 사용 예:
    //   RigValueView value;
    //   if (rig.FindMetadata(bone, lengthName, value) && value.Type() == RigValueType::Float) {
    //       length = value.Get<double>();
    //   }
    bool FindMetadata(uint32 element, Name name, RigValueView& value,
                      uint32 module = NoModule) const noexcept;

    // 타입은 보지 않는다.
    bool HasMetadata(uint32 element, Name name, uint32 module = NoModule) const noexcept {
        return FindMetadataIndex(element, name, module) != NoElement;
    }

    // 이 이름의 메타데이터를 쓸 자리다. 없으면 기본값이나 빈 배열로 만든다. 있는데 타입이나
    // 배열인지가 다르면 새 타입의 기본값으로 바꾼다. 자리는 FindMetadata의 value와 같은 동안
    // 유효하다. 오류: InvalidArgument(빈 이름), OutOfMemory. 실패하면 바뀐 것이 없다.
    //
    // 사용 예:
    //   auto slot = rig.EnsureMetadata(bone, lengthName, RigValueType::Float, false);
    //   if (!slot) { return Result<void>::Failure(slot.Error()); }
    //   slot.Value().Get<double>() = length;
    Result<RigValueSlot> EnsureMetadata(uint32 element, Name name, RigValueType type, bool isArray,
                                        uint32 module = NoModule) noexcept;

    // 그 이름의 값을 source와 같은 배열로 한다. 없으면 만들고, 타입이 달라도 된다. 오류:
    // InvalidArgument(빈 이름), OutOfMemory. 실패하면 앞의 값이 남는다. source는 이 계층의
    // 다른 메타데이터가 아니어야 한다. 새 자리를 만들 때 옮겨진다.
    Result<void> SetMetadataArray(uint32 element, Name name, const RigArray& source,
                                  uint32 module = NoModule) noexcept;

    // 있던 것을 지웠으면 참이다.
    bool RemoveMetadata(uint32 element, Name name, uint32 module = NoModule) noexcept;
    // module이 단 것을 모두 지운다. 지운 것이 있으면 참이다.
    bool ClearMetadata(uint32 element, uint32 module = NoModule) noexcept;

    // 어느 모듈이 달았든 센다.
    uint32 MetadataCount(uint32 element) const noexcept;
    // index번째 메타데이터의 이름이다. 마지막에 만든 것이 0이다.
    Name MetadataName(uint32 element, uint32 index) const noexcept;

    // --- 모듈의 메타데이터 --- 요소가 아니라 모듈에 단다(18.9절). 어느 모듈이 적었는지는 나누지
    // 않는다. module이 NoModule이면 rig 자신의 것이다. 규칙과 오류는 요소의 것과 같다.

    // 사용 예(팔 모듈이 몸통 모듈이 적어 둔 길이를 읽는다):
    //   RigValueView value;
    //   if (rig.FindModuleMetadata(rig.ParentModule(arm), lengthName, value)) { ... }
    bool FindModuleMetadata(uint32 module, Name name, RigValueView& value) const noexcept;
    Result<RigValueSlot> EnsureModuleMetadata(uint32 module, Name name, RigValueType type,
                                              bool isArray) noexcept;
    Result<void> SetModuleMetadataArray(uint32 module, Name name, const RigArray& source) noexcept;
    // module에 단 것을 모두 뺀다.
    void ClearModuleMetadata(uint32 module) noexcept;

private:
    friend class RigHierarchyBuilder;

    static constexpr uint32 PoseCount = 2;

    // local과 global이 함께 낡는 일은 없다. global이 낡은 요소를 따르는 요소는 global이 모두
    // 낡았다.
    struct ElementPose {
        Transform3d local;
        Transform3d global;
        bool isLocalValid = true;
        bool isGlobalValid = false;
    };

    struct Module {
        Name name;
        uint32 parent = NoModule;
        uint32 firstMetadata = NoElement;
    };

    struct Element {
        RigElementKey key;
        // 모듈의 요소일 때만 있다.
        Name shortName;
        uint32 module = NoModule;
        // 전체 이름이 어느 모듈의 짧은 이름과 같거나 같았다. 그 모듈 안에서는 가려지므로 번호를
        // 기억한 쪽도 다시 찾아야 한다.
        bool hasShortNamesake = false;
        // 컨트롤이나 커브면 그 자료의 번호다.
        uint32 detail = NoElement;
        uint32 firstParent = NoElement;
        uint32 lastParent = NoElement;
        uint32 firstChild = NoElement;
        uint32 lastChild = NoElement;
        uint32 parentCount = 0;
        uint32 firstTag = NoElement;
        uint32 firstMetadata = NoElement;
        ElementPose poses[PoseCount];
    };

    // 부모와 자식을 잇는다. 부모의 자식 목록과 자식의 부모 목록에 함께 든다.
    struct Link {
        uint32 parent = NoElement;
        uint32 child = NoElement;
        uint32 nextParent = NoElement;
        uint32 nextChild = NoElement;
        RigParentWeight weights[PoseCount];
    };

    struct Control {
        RigControlSettings settings;
        Transform3d offsets[PoseCount];
        // local의 회전을 각도 셋으로 기억한 것이다. 한 바퀴를 넘은 것을 잃지 않는다.
        Rotator<double> angles[PoseCount];
    };

    struct Curve {
        double value = 0.0;
        bool hasValue = false;
    };

    struct Tag {
        Name name;
        // 단 모듈이다.
        uint32 module = NoModule;
        uint32 next = NoElement;
    };

    struct Metadata {
        explicit Metadata(Allocator& allocator) noexcept : value(RigValueType::Float, allocator) {
        }

        Name name;
        // 단 모듈이다.
        uint32 module = NoModule;
        // 배열이 아니면 원소가 하나다. 지워도 메모리를 남겨 다음에 쓴다.
        RigArray value;
        bool isArray = false;
        uint32 next = NoElement;
    };

    static constexpr uint32 IndexOf(RigPoseKind pose) noexcept {
        return static_cast<uint32>(pose);
    }

    // 어느 모듈이든 key를 짧은 이름으로 갖는지다. O(모듈 수).
    bool HasShortNamesake(const RigElementKey& key) const noexcept;

    // 모듈의 요소에만 쓴다.
    static RigModuleElementKey ShortKey(const Element& element) noexcept {
        return RigModuleElementKey{element.module, {element.key.kind, element.shortName}};
    }

    const Control& ControlOf(uint32 element) const noexcept {
        ROCKS_ASSERT(Kind(element) == RigElementKind::Control);
        return controls_[elements_[element].detail];
    }

    Control& ControlOf(uint32 element) noexcept {
        ROCKS_ASSERT(Kind(element) == RigElementKind::Control);
        return controls_[elements_[element].detail];
    }

    const Curve& CurveOf(uint32 element) const noexcept {
        ROCKS_ASSERT(Kind(element) == RigElementKind::Curve);
        return curves_[elements_[element].detail];
    }

    // 요소의 local에 오프셋을 더한 것이다.
    Transform3d OffsetLocal(uint32 element, uint32 pose) const noexcept;
    // 부모의 global은 이미 구한 것이어야 한다.
    RigParentBlend BlendParents(uint32 element, uint32 pose) const noexcept;
    // base를 부모들의 global에 붙인다. 부모의 global은 이미 구한 것이어야 한다.
    Transform3d ApplyParents(uint32 element, uint32 pose, const Transform3d& base) const noexcept;
    // ApplyParents의 역이다. 되구할 수 없는 성분은 previous의 것이다.
    Transform3d RemoveParents(uint32 element, uint32 pose, const Transform3d& global,
                              const Transform3d& previous) const noexcept;
    void UpdateGlobal(uint32 element, uint32 pose) const noexcept;
    void UpdateParents(uint32 element, uint32 pose) const noexcept;
    void UpdateLocal(uint32 element, uint32 pose) const noexcept;
    void ComputeLocal(uint32 element, uint32 pose) const noexcept;
    Transform3d LocalFromGlobal(uint32 element, uint32 pose,
                                const Transform3d& global) const noexcept;

    // element를 따르는 요소의 global을 낡게 한다. element가 바뀌기 전에 부른다.
    void InvalidateFollowers(uint32 element, uint32 pose) noexcept;
    // element의 자식이 제자리에 있게 한다. element가 바뀌기 전에 부른다.
    void HoldChildren(uint32 element, uint32 pose) noexcept;
    void WriteLocal(uint32 element, uint32 pose, const Transform3d& local,
                    RigChildMotion children) noexcept;
    void WriteGlobal(uint32 element, uint32 pose, const Transform3d& global,
                     RigChildMotion children) noexcept;
    void WriteControlValue(uint32 element, uint32 pose, const RigControlValue& value,
                           RigChildMotion children) noexcept;
    // 각도는 nearest에 가장 가까운 것이다. local이 낡았으면 먼저 맞춰 둔다.
    void WriteControlLocal(uint32 element, uint32 pose, const Transform3d& local,
                           const Rotator<double>& nearest, RigChildMotion children) noexcept;
    void InvalidateGlobals(uint32 pose) noexcept;
    bool ResetParents(RigElementKind kind) noexcept;

    // 계층을 한 번 훑을 때 visits_에 적을 새 표시다.
    uint32 BeginVisit() const noexcept;
    // 조상을 찾을 때 볼 요소를 더한다. BeginVisit와 stack_.Clear 뒤에 부른다.
    void SearchFrom(uint32 element) const noexcept;
    // 더한 요소들이나 그 조상에 other가 있는지다. 요소마다 한 번만 본다.
    bool SearchReaches(uint32 other, uint32 pose) const noexcept;
    uint32 FindLink(uint32 element, uint32 parent) const noexcept;
    uint32 LinkAt(uint32 element, uint32 index) const noexcept;
    // 따르는 관계가 바뀌었다. ParentRank가 다시 센다.
    void MarkRanksStale() noexcept {
        areRanksValid_[0] = false;
        areRanksValid_[1] = false;
    }
    void UpdateRanks(uint32 pose) const noexcept;
    // 요소의 부모 가중을 바꾸는 edit를 앞뒤로 감싼다.
    template <class Edit>
    void ChangeParents(uint32 element, uint32 pose, RigParentChange change, Edit&& edit) noexcept;
    void AppendLink(uint32 link) noexcept;
    // 가중이 0인 부모를 목록에 더한다. links_의 자리는 이미 얻었어야 한다.
    void AddUnfollowedLink(uint32 element, uint32 parent) noexcept;

    // 메타데이터의 목록은 요소마다, 모듈마다, 그리고 rig 자신에 하나씩이다. first는 목록의 첫
    // 항목이다. 고치는 함수가 받는 first는 목록이 든 자리의 것이다.
    const uint32& FirstModuleMetadata(uint32 module) const noexcept {
        return module == NoModule ? ownMetadata_ : modules_[module].firstMetadata;
    }

    uint32& FirstModuleMetadata(uint32 module) noexcept {
        return module == NoModule ? ownMetadata_ : modules_[module].firstMetadata;
    }

    uint32 FindMetadataIndex(uint32 element, Name name, uint32 module) const noexcept {
        return FindListed(elements_[element].firstMetadata, name, module);
    }

    uint32 FindListed(uint32 first, Name name, uint32 module) const noexcept;
    bool ReadListed(uint32 first, Name name, RigValueView& value, uint32 module) const noexcept;
    Result<RigValueSlot> EnsureListed(uint32& first, Name name, RigValueType type, bool isArray,
                                      uint32 module) noexcept;
    Result<void> SetListedArray(uint32& first, Name name, const RigArray& source,
                                uint32 module) noexcept;
    // CopyFrom이 실패하지 않고 옮길 자리를 얻는다. 지금 내용은 그대로다.
    Result<void> ReserveMetadata(const RigHierarchy& source) noexcept;
    void CopyMetadata(const RigHierarchy& source) noexcept;
    // name의 항목의 번호다. 없으면 쓰지 않는 항목(freeMetadata_)을 준다. LinkMetadata를 부르기
    // 전에는 목록에 없다.
    Result<uint32> TakeMetadata(uint32 first, Name name, uint32 module) noexcept;
    void LinkMetadata(uint32& first, Name name, uint32 module) noexcept;
    // 목록에서 뺀 항목을 다시 쓸 수 있게 한다.
    void FreeMetadata(uint32 index) noexcept;

    // 읽는 함수가 낡은 변환을 구해 넣는다.
    mutable Array<Element> elements_;
    Array<Link> links_;
    mutable Array<Control> controls_;
    Array<Curve> curves_;
    Array<Tag> tags_;
    uint32 freeTag_ = NoElement;
    Array<Metadata> metadata_;
    uint32 freeMetadata_ = NoElement;
    uint32 ownMetadata_ = NoElement;
    HashMap<RigElementKey, uint32> indices_;
    Array<Module> modules_;
    HashMap<RigModuleElementKey, uint32> shortIndices_;
    uint32 topologyVersion_ = 0;

    // 계층을 훑을 때 쓴다. 크기는 요소의 수와 같다.
    mutable Array<uint32> stack_;
    mutable Array<uint32> visits_;
    mutable uint32 visit_ = 0;
    mutable uint64 visitedCount_ = 0;
    // 요소마다 Initial과 Current의 차례 둘이다. 자리는 요소를 더할 때 얻고 내용은 읽을 때 채운다.
    mutable Array<uint32> ranks_;
    mutable bool areRanksValid_[PoseCount] = {};
};

} // namespace rocks
