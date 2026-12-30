#include "ControlRigModuleElements.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

using Kind = ControlRigProblem::Kind;

constexpr uint32 NoElement = RigHierarchy::NoElement;

bool IsEmptyName(Name name) noexcept {
    return !name.IsValid() || name.IsNone();
}

template <typename Enum>
bool IsWithin(Enum value, Enum last) noexcept {
    return static_cast<uint32>(value) <= static_cast<uint32>(last);
}

RigParentWeight ToWeight(const Vec3d& weight) noexcept {
    return RigParentWeight(weight.x, weight.y, weight.z);
}

// 에셋의 컨트롤을 실행용 설정으로 바꾼다. 거짓이면 kind에 까닭을 적는다.
bool ReadControlSettings(const ControlRigControl& control, RigControlSettings& settings,
                         Kind& kind) noexcept {
    if (!IsWithin(control.type, RigControlType::Transform) ||
        !IsWithin(control.role, RigControlRole::Display) ||
        !IsWithin(control.primaryAxis, RigControlAxis::Z) ||
        !IsWithin(control.rotationOrder, RigRotationOrder::ZYX)) {
        kind = Kind::InvalidKind;
        return false;
    }

    settings.type = control.type;
    settings.role = control.role;
    settings.primaryAxis = control.primaryAxis;
    settings.rotationOrder = control.rotationOrder;
    const uint32 count = RigControlNumberCount(control.type);
    kind = Kind::InvalidLimits;
    if (!control.limits.IsEmpty() && control.limits.Size() != count) {
        return false;
    }

    for (usize index = 0; index < control.limits.Size(); ++index) {
        const ControlRigLimit& limit = control.limits[index];
        settings.limits[index] = {.minimum = limit.minimum,
                                  .maximum = limit.maximum,
                                  .hasMinimum = limit.hasMinimum,
                                  .hasMaximum = limit.hasMaximum};
        if (!settings.limits[index].IsFinite()) {
            return false;
        }
    }

    kind = Kind::InvalidValue;
    if (!control.value.IsEmpty() && control.value.Size() != count) {
        return false;
    }

    for (const double number : control.value) {
        if (!math::IsFinite(number)) {
            return false;
        }
    }

    settings.shape = {.isVisible = control.isShapeVisible,
                      .color = control.shapeColor,
                      .name = control.shapeName,
                      .transform = control.shapeTransform};
    kind = Kind::InvalidTransform;
    return settings.IsValid();
}

// 계층에 넣을 요소들이다. rig 하나를 혼자 읽거나, 조립 rig의 계층에 모듈 하나를 더한다.
struct ElementSource {
    Span<const ControlRigElement> elements;
    Span<const ControlRigControl> controls;
    // 모듈이면 비어 있다. 앞에서 검사했다.
    Span<const ControlRigConnector> connectors;
    // 여기부터는 모듈일 때만 있다.
    const ControlRigModuleData* module = nullptr;
    uint32 moduleIndex = RigHierarchy::NoModule;
    const RigConnections* connections = nullptr;
};

// 잘못을 만나면 적고 다음으로 간다. 돌려주는 오류는 할당처럼 에셋을 고쳐도 남는 것뿐이다.
class HierarchyReader {
public:
    HierarchyReader(const ElementSource& source, RigHierarchy& out,
                    Array<ControlRigProblem>* problems) noexcept
        : source_(source), out_(out), builder_(out), problems_(problems),
          controls_(out.GetAllocator()), usedControls_(out.GetAllocator()),
          skipped_(out.GetAllocator()), added_(out.GetAllocator()), sources_(out.GetAllocator()),
          value_(RigValueType::Float, out.GetAllocator()) {
    }

    Result<void> Read() noexcept;

    // 선택 커넥터를 잇지 않아 넣지 않을 요소다. Read보다 먼저 부른다.
    Result<void> SkipDependents(Span<const ControlRigModuleRig::Dependent> dependents) noexcept;

private:
    Result<void> Report(const ControlRigProblem& problem) noexcept {
        hasProblems_ = true;
        return problems_ != nullptr ? problems_->TryPushBack(problem) : Result<void>::Success();
    }

    Result<void> ReportElement(Kind kind, uint32 element,
                               uint32 item = ControlRigProblem::None) noexcept {
        return Report({.kind = kind, .element = element, .item = item});
    }

    Result<void> ReportControl(Kind kind, uint32 control) noexcept {
        return Report({.kind = kind, .control = control});
    }

    Result<void> ReportConnector(Kind kind, uint32 connector,
                                 uint32 item = ControlRigProblem::None) noexcept {
        return Report({.kind = kind, .item = item, .connector = connector});
    }

    Result<void> CheckConnectors() noexcept;
    Result<void> CheckConnector(uint32 index) noexcept;
    Result<void> CheckRules(uint32 index) noexcept;
    Result<void> IndexControls() noexcept;
    Result<void> AddElements() noexcept;
    Result<void> AddParents() noexcept;
    Result<void> AddDetails() noexcept;
    Result<void> FindUnusedControls() noexcept;

    // index번째 요소를 더하고 added_에 적는다.
    Result<void> AddElement(uint32 index) noexcept;
    // 설정이 없거나 틀렸으면 알리고 거짓이다.
    Result<bool> FindControlSettings(uint32 index, RigControlSettings& settings) noexcept;
    Result<void> AddParent(uint32 index, uint32 item) noexcept;
    // 이름이 connector인 커넥터다. 없으면 nullptr이다.
    const ControlRigConnector* FindConnector(Name connector) const noexcept;
    // 부모로 적은 커넥터가 이은 요소다. 없으면 NoElement다.
    uint32 PreviewTarget(const ControlRigConnector& connector) const noexcept;
    // 부모로 적은 것이 가리키는 요소다. 없으면 NoElement다.
    uint32 FindParent(const ControlRigParent& parent,
                      const ControlRigConnector* connector) const noexcept;
    // 부모 목록의 item과 앞의 다른 부모가 같은 요소다. 큰 가중으로 합친다.
    Result<void> MergeParent(uint32 index, uint32 item, uint32 target) noexcept;
    void SetControlValue(uint32 index) noexcept;
    Result<void> AddMetadata(uint32 index, uint32 item) noexcept;

    const ElementSource& source_;
    RigHierarchy& out_;
    RigHierarchyBuilder builder_;
    Array<ControlRigProblem>* problems_ = nullptr;
    // 이름마다 source_.controls의 번호다.
    HashMap<Name, uint32> controls_;
    Array<bool> usedControls_;
    // source_.elements의 번호마다 넣지 않을 것인지다. 넣지 않을 것이 없으면 비어 있다.
    Array<bool> skipped_;
    // source_.elements의 번호마다 계층의 번호다. 잘못이 있어 더하지 않았으면 NoElement다.
    Array<uint32> added_;
    // 계층의 번호마다 source_.elements의 번호다.
    Array<uint32> sources_;
    RigArray value_;
    bool hasProblems_ = false;
};

Result<void> HierarchyReader::Read() noexcept {
    if (source_.elements.Size() > RigHierarchy::MaxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    using Step = Result<void> (HierarchyReader::*)() noexcept;
    constexpr Step Steps[] = {
        &HierarchyReader::CheckConnectors, &HierarchyReader::IndexControls,
        &HierarchyReader::AddElements,     &HierarchyReader::AddParents,
        &HierarchyReader::AddDetails,      &HierarchyReader::FindUnusedControls};
    for (const Step step : Steps) {
        if (auto done = (this->*step)(); !done) {
            return done;
        }
    }

    return hasProblems_ ? Result<void>::Failure(ErrorCode::InvalidArgument)
                        : Result<void>::Success();
}

Result<void>
HierarchyReader::SkipDependents(Span<const ControlRigModuleRig::Dependent> dependents) noexcept {
    const ControlRigModuleRig& rig = *source_.module->rig;
    for (const ControlRigModuleRig::Dependent& dependent : dependents) {
        const Name connector = rig.connectors[dependent.connector].name;
        if (IsRigConnected(out_, *source_.connections, connector)) {
            continue;
        }

        if (skipped_.IsEmpty()) {
            if (auto resized = skipped_.TryResize(source_.elements.Size()); !resized) {
                return resized;
            }

            for (bool& isSkipped : skipped_) {
                isSkipped = false;
            }
        }

        skipped_[dependent.element] = true;
    }

    return Result<void>::Success();
}

Result<void> HierarchyReader::CheckConnectors() noexcept {
    if (source_.connectors.IsEmpty()) {
        return Result<void>::Success();
    }

    bool hasPrimary = false;
    for (uint32 index = 0; index < source_.connectors.Size(); ++index) {
        if (auto checked = CheckConnector(index); !checked) {
            return checked;
        }

        if (!source_.connectors[index].isPrimary) {
            continue;
        }

        if (hasPrimary) {
            if (auto reported = ReportConnector(Kind::RepeatedPrimary, index); !reported) {
                return reported;
            }
        }

        hasPrimary = true;
    }

    return hasPrimary ? Result<void>::Success() : ReportConnector(Kind::MissingPrimary, 0);
}

Result<void> HierarchyReader::CheckConnector(uint32 index) noexcept {
    const ControlRigConnector& connector = source_.connectors[index];
    if (IsEmptyName(connector.name)) {
        if (auto reported = ReportConnector(Kind::EmptyName, index); !reported) {
            return reported;
        }
    } else if (FindConnector(connector.name) != &connector) {
        if (auto reported = ReportConnector(Kind::RepeatedName, index); !reported) {
            return reported;
        }
    }

    if (connector.isPrimary &&
        (connector.isOptional || connector.isArray || connector.isAfterConstruction)) {
        if (auto reported = ReportConnector(Kind::InvalidPrimary, index); !reported) {
            return reported;
        }
    }

    for (uint32 item = 0; item < connector.previewTargets.Size(); ++item) {
        const ControlRigTarget& target = connector.previewTargets[item];
        if (IsWithin(target.kind, RigElementKind::Socket) && !IsEmptyName(target.name) &&
            (item == 0 || connector.isArray)) {
            continue;
        }

        if (auto reported = ReportConnector(Kind::InvalidTarget, index, item); !reported) {
            return reported;
        }
    }

    return CheckRules(index);
}

Result<void> HierarchyReader::CheckRules(uint32 index) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    using RuleKind = ControlRigConnectorRuleKind;
    const Span<const ControlRigConnectorRule> rules = source_.connectors[index].rules.View();
    for (uint32 item = 0; item < rules.Size(); ++item) {
        const ControlRigConnectorRule& rule = rules[item];
        const bool isOutside = rule.parent == ControlRigConnectorRule::NoParent;
        bool isValid = static_cast<uint32>(rule.kind) < ControlRigConnectorRuleKindCount;
        if (!isOutside) {
            isValid = isValid && rule.parent >= 0 && static_cast<uint32>(rule.parent) < item &&
                      (rules[static_cast<uint32>(rule.parent)].kind == RuleKind::All ||
                       rules[static_cast<uint32>(rule.parent)].kind == RuleKind::Any);
        }

        if (rule.kind == RuleKind::Kind) {
            isValid = isValid && IsWithin(rule.elementKind, RigElementKind::Socket);
        } else if (rule.kind == RuleKind::Tag) {
            isValid = isValid && !IsEmptyName(rule.tag);
        } else if (rule.kind == RuleKind::Count) {
            // 후보를 거르지 않으므로 다른 규칙과 묶을 수 없다.
            isValid = isValid && isOutside && (rule.maximum == 0 || rule.minimum <= rule.maximum);
        }

        if (isValid) {
            continue;
        }

        if (auto reported = ReportConnector(Kind::InvalidRule, index, item); !reported) {
            return reported;
        }
    }
#else
    (void)index;
#endif
    return Result<void>::Success();
}

const ControlRigConnector* HierarchyReader::FindConnector(Name connector) const noexcept {
    for (const ControlRigConnector& candidate : source_.connectors) {
        if (candidate.name == connector) {
            return &candidate;
        }
    }

    return nullptr;
}

uint32 HierarchyReader::FindParent(const ControlRigParent& parent,
                                   const ControlRigConnector* connector) const noexcept {
    if (source_.module != nullptr && parent.kind == RigElementKind::Connector) {
        return source_.connections->Find(out_, parent.name);
    }

    // 모듈이면 자기 요소의 짧은 이름을 먼저 본다.
    return connector != nullptr
               ? PreviewTarget(*connector)
               : out_.FindFrom(source_.moduleIndex, RigElementKey{parent.kind, parent.name});
}

uint32 HierarchyReader::PreviewTarget(const ControlRigConnector& connector) const noexcept {
    return connector.previewTargets.IsEmpty() ? NoElement
                                              : out_.Find(connector.previewTargets[0].Key());
}

Result<void> HierarchyReader::IndexControls() noexcept {
    if (auto resized = usedControls_.TryResize(source_.controls.Size()); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < source_.controls.Size(); ++index) {
        const Name name = source_.controls[index].name;
        if (!IsEmptyName(name) && !controls_.Contains(name)) {
            if (auto inserted = controls_.Insert(name, index); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            continue;
        }

        // 쓰는 요소가 없다고 다시 알리지 않는다.
        usedControls_[index] = true;
        const Kind kind = IsEmptyName(name) ? Kind::EmptyName : Kind::RepeatedName;
        if (auto reported = ReportControl(kind, index); !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> HierarchyReader::AddElements() noexcept {
    if (auto reserved = added_.TryReserve(source_.elements.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < source_.elements.Size(); ++index) {
        (void)added_.TryPushBack(NoElement);
        if (auto added = AddElement(index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> HierarchyReader::AddElement(uint32 index) noexcept {
    const ControlRigElement& element = source_.elements[index];
    if (!skipped_.IsEmpty() && skipped_[index]) {
        return Result<void>::Success();
    }

    if (!IsWithin(element.kind, RigElementKind::Socket)) {
        return ReportElement(Kind::InvalidKind, index);
    }

    if (IsEmptyName(element.name)) {
        return ReportElement(Kind::EmptyName, index);
    }

    const Name name =
        source_.module != nullptr ? source_.module->elementNames[index] : element.name;
    if (out_.Find({element.kind, name}) != NoElement) {
        return ReportElement(Kind::RepeatedName, index);
    }

    Result<uint32> added = Result<uint32>::Failure(ErrorCode::InvalidArgument);
    switch (element.kind) {
    case RigElementKind::Bone:
        added = builder_.AddBone(name, NoElement, element.transform);
        break;
    case RigElementKind::Pivot:
        added = builder_.AddPivot(name, NoElement, element.transform);
        break;
    case RigElementKind::Curve:
        added = builder_.AddCurve(name);
        break;
    case RigElementKind::Socket:
        added = builder_.AddSocket(name, NoElement, element.transform);
        break;
    case RigElementKind::Connector:
        // 앞에서 거른다.
        break;
    case RigElementKind::Control: {
        RigControlSettings settings;
        auto found = FindControlSettings(index, settings);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            return Result<void>::Success();
        }

        added = builder_.AddControl(name, NoElement, settings, element.transform);
        break;
    }
    }

    if (added) {
        added_[index] = added.Value();
        if (source_.module != nullptr) {
            return builder_.SetModule(added.Value(), source_.moduleIndex, element.name);
        }

        return sources_.TryPushBack(uint32(index));
    }

    return added.Error() == ErrorCode::InvalidArgument
               ? ReportElement(Kind::InvalidTransform, index)
               : Result<void>::Failure(added.Error());
}

Result<bool> HierarchyReader::FindControlSettings(uint32 index,
                                                  RigControlSettings& settings) noexcept {
    const auto reject = [](Result<void> reported) noexcept {
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    };
    const uint32* const found = controls_.Find(source_.elements[index].name);
    if (found == nullptr) {
        return reject(ReportElement(Kind::MissingControl, index));
    }

    usedControls_[*found] = true;
    Kind kind = Kind::InvalidKind;
    return ReadControlSettings(source_.controls[*found], settings, kind)
               ? Result<bool>::Success(true)
               : reject(ReportControl(kind, *found));
}

Result<void> HierarchyReader::AddParents() noexcept {
    for (uint32 index = 0; index < source_.elements.Size(); ++index) {
        const usize count = added_[index] != NoElement ? source_.elements[index].parents.Size() : 0;
        for (uint32 item = 0; item < count; ++item) {
            if (auto added = AddParent(index, item); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> HierarchyReader::AddParent(uint32 index, uint32 item) noexcept {
    const uint32 element = added_[index];
    const ControlRigParent& parent = source_.elements[index].parents[item];
    if (!IsWithin(parent.kind, RigElementKind::Connector)) {
        return ReportElement(Kind::InvalidKind, index, item);
    }

    const ControlRigConnector* const connector =
        parent.kind == RigElementKind::Connector ? FindConnector(parent.name) : nullptr;
    const uint32 target = FindParent(parent, connector);
    if (connector != nullptr) {
        if (connector->isArray || connector->isAfterConstruction) {
            return ReportElement(Kind::InvalidParent, index, item);
        }
    } else if (target == NoElement) {
        return ReportElement(Kind::UnknownParent, index, item);
    } else if (!source_.connectors.IsEmpty() && !source_.elements[index].isFromSkeleton &&
               source_.elements[sources_[target]].isFromSkeleton) {
        return ReportElement(Kind::SkeletonParent, index, item);
    }

    // 본과 채널은 부모 하나를 그대로 따른다.
    const RigElementKind kind = out_.Kind(element);
    const bool hasWeights = HasRigParentWeights(kind) &&
                            !(kind == RigElementKind::Control &&
                              out_.ControlSettings(element).role == RigControlRole::Channel);
    if (!hasWeights && item != 0) {
        return ReportElement(Kind::InvalidParent, index, item);
    }

    const RigParentWeight weight = ToWeight(parent.weight);
    if (hasWeights && !weight.IsFinite()) {
        return ReportElement(Kind::InvalidTransform, index, item);
    }

    // 이은 것이 없는 커넥터다.
    if (target == NoElement) {
        return Result<void>::Success();
    }

    // 적힌 변환은 부모 기준이다.
    auto added = hasWeights
                     ? builder_.AddParent(element, target, weight, RigParentChange::KeepLocal)
                     : builder_.SetParent(element, target, RigParentChange::KeepLocal);
    if (added) {
        return added;
    }

    switch (added.Error()) {
    case ErrorCode::AlreadyExists:
        return MergeParent(index, item, target);
    case ErrorCode::CycleDetected:
        return ReportElement(Kind::ParentCycle, index, item);
    case ErrorCode::InvalidArgument:
    case ErrorCode::CapacityExceeded:
        return ReportElement(Kind::InvalidParent, index, item);
    default:
        return added;
    }
}

Result<void> HierarchyReader::MergeParent(uint32 index, uint32 item, uint32 target) noexcept {
    const Array<ControlRigParent>& parents = source_.elements[index].parents;
    for (uint32 earlier = 0; earlier < item; ++earlier) {
        if (parents[earlier].kind == parents[item].kind &&
            parents[earlier].name == parents[item].name) {
            return ReportElement(Kind::RepeatedParent, index, item);
        }
    }

    const uint32 element = added_[index];
    uint32 place = 0;
    while (out_.Parent(element, place) != target) {
        ++place;
    }

    const RigParentWeight first = out_.ParentWeight(element, place);
    const RigParentWeight second = ToWeight(parents[item].weight);
    const RigParentWeight weight(math::Max(first.translation, second.translation),
                                 math::Max(first.rotation, second.rotation),
                                 math::Max(first.scale, second.scale));
    for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
        auto changed =
            out_.SetParentWeight(element, target, weight, RigParentChange::KeepLocal, pose);
        if (!changed) {
            return changed.Error() == ErrorCode::CycleDetected
                       ? ReportElement(Kind::ParentCycle, index, item)
                       : Move(changed);
        }
    }

    return Result<void>::Success();
}

Result<void> HierarchyReader::AddDetails() noexcept {
    for (uint32 index = 0; index < source_.elements.Size(); ++index) {
        const uint32 element = added_[index];
        if (element == NoElement) {
            continue;
        }

        if (out_.Kind(element) == RigElementKind::Control) {
            SetControlValue(index);
        }

        const ControlRigElement& source = source_.elements[index];
        for (uint32 item = 0; item < source.tags.Size(); ++item) {
            auto added = IsEmptyName(source.tags[item])
                             ? ReportElement(Kind::EmptyTag, index, item)
                             : out_.AddTag(element, source.tags[item], source_.moduleIndex);
            if (!added) {
                return added;
            }
        }

        for (uint32 item = 0; item < source.metadata.Size(); ++item) {
            if (auto added = AddMetadata(index, item); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void HierarchyReader::SetControlValue(uint32 index) noexcept {
    const uint32 element = added_[index];
    const ControlRigControl& control =
        source_.controls[*controls_.Find(source_.elements[index].name)];
    if (control.value.IsEmpty()) {
        return;
    }

    RigControlValue value;
    for (usize number = 0; number < control.value.Size(); ++number) {
        value.numbers[number] = control.value[number];
    }

    // 수가 유한한지는 FindControlSettings가 보았다.
    (void)out_.SetControlValue(element, value, RigPoseKind::Initial);
    (void)out_.SetControlValue(element, value, RigPoseKind::Current);
}

Result<void> HierarchyReader::AddMetadata(uint32 index, uint32 item) noexcept {
    const uint32 element = added_[index];
    const ControlRigMetadata& source = source_.elements[index].metadata[item];
    RigValueView previous;
    if (IsEmptyName(source.name) || source.type == RigValueType::PoseItem ||
        out_.FindMetadata(element, source.name, previous, source_.moduleIndex)) {
        return ReportElement(Kind::InvalidMetadata, index, item);
    }

    auto read = ReadControlRigValue(source.value, source.type, source.isArray, value_);
    if (!read) {
        return read.Error() == ErrorCode::InvalidArgument
                   ? ReportElement(Kind::InvalidMetadata, index, item)
                   : Result<void>::Failure(read.Error());
    }

    // 다른 모듈이 읽어도 적은 모듈의 이름으로 찾는다.
    if (source.type == RigValueType::Element) {
        for (RigElementRef& item : value_.Values<RigElementRef>()) {
            item.scope = source_.moduleIndex;
        }
    }

    auto slot =
        out_.EnsureMetadata(element, source.name, source.type, source.isArray, source_.moduleIndex);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    if (source.isArray) {
        return slot.Value().CopyFrom(value_);
    }

    platform::MemoryCopy(slot.Value().Data(), value_.At(0), value_.ByteCount());
    return Result<void>::Success();
}

Result<void> HierarchyReader::FindUnusedControls() noexcept {
    // 넣지 않은 요소의 설정이 남는다. 모듈 rig를 읽을 때 이미 보았다.
    if (source_.module != nullptr) {
        return Result<void>::Success();
    }

    for (uint32 index = 0; index < usedControls_.Size(); ++index) {
        if (usedControls_[index]) {
            continue;
        }

        if (auto reported = ReportControl(Kind::UnusedControl, index); !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace

const char* DescribeControlRigProblem(ControlRigProblem::Kind kind) noexcept {
    switch (kind) {
    case Kind::InvalidKind:
        return "a type or an option has an unknown value";
    case Kind::EmptyName:
        return "the name is empty";
    case Kind::RepeatedName:
        return "an earlier entry of the same type has the same name";
    case Kind::InvalidTransform:
        return "a transform or a weight is not finite or has no rotation";
    case Kind::UnknownParent:
        return "the parent is not in the rig";
    case Kind::InvalidParent:
        return "the element cannot follow this parent";
    case Kind::RepeatedParent:
        return "the parent is already in the list";
    case Kind::ParentCycle:
        return "the parent follows this element";
    case Kind::MissingControl:
        return "the control has no settings";
    case Kind::UnusedControl:
        return "no control element uses the settings";
    case Kind::InvalidLimits:
        return "the limits do not match the control type";
    case Kind::InvalidValue:
        return "the initial value does not match the control type";
    case Kind::EmptyTag:
        return "a tag is empty";
    case Kind::InvalidMetadata:
        return "the metadata has no name, repeats a name or has a value of another type";
    case Kind::SkeletonParent:
        return "an element of a module rig follows a skeleton bone; follow a connector instead";
    case Kind::MissingPrimary:
        return "the rig has connectors but no primary connector";
    case Kind::RepeatedPrimary:
        return "the rig already has a primary connector";
    case Kind::InvalidPrimary:
        return "the primary connector cannot be optional, take several targets or wait for the "
               "construction";
    case Kind::InvalidTarget:
        return "a preview target cannot be used";
    case Kind::InvalidRule:
        return "a rule has an invalid value or is not inside an earlier All or Any rule";
    }

    return "";
}

Result<void> BuildRigHierarchy(const ControlRig& rig, RigHierarchy& out,
                               Array<ControlRigProblem>* problems) noexcept {
    if (problems != nullptr) {
        problems->Clear();
    }

    RigHierarchyBuilder(out).Clear();
    const ElementSource source{
        .elements = rig.elements.View(),
        .controls = rig.controls.View(),
        .connectors = rig.connectors.View(),
    };
    HierarchyReader reader(source, out, problems);
    auto read = reader.Read();
    if (!read) {
        RigHierarchyBuilder(out).Clear();
    }

    return read;
}

bool IsRigConnected(const RigHierarchy& hierarchy, const RigConnections& connections,
                    Name connector) noexcept {
    const Span<const RigElementRef> targets = connections.Targets(connector);
    for (const RigElementRef& target : targets) {
        const uint32 found = hierarchy.Find(target.key);
        if (found == NoElement || !hierarchy.AllowsChildren(found)) {
            return false;
        }
    }

    return !targets.IsEmpty();
}

Result<void> AddModuleElements(const ControlRigModuleData& module, uint32 moduleIndex,
                               const RigConnections& connections, RigHierarchy& out) noexcept {
    const ElementSource source{
        .elements = module.rig->elements.View(),
        .controls = module.rig->controls.View(),
        .connectors = {},
        .module = &module,
        .moduleIndex = moduleIndex,
        .connections = &connections,
    };
    HierarchyReader reader(source, out, nullptr);
    auto skipped = reader.SkipDependents(module.rig->dependents.View());
    return skipped ? reader.Read() : Move(skipped);
}

} // namespace rocks
