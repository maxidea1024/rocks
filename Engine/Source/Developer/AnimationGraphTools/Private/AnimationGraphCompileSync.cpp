#include "AnimationGraphCompilation.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationSyncMethod.h>
#include <AnimationGraph/AnimationSyncRole.h>
#include <NodeGraph/NodePropertyReader.h>

// 동기 그룹의 속성과 이름을 확인한다(Docs/Design/AnimationGraph 18.2·18.8절).
namespace rocks {

namespace {

bool IsSampleKey(StringView key) noexcept {
    return key == AnimationClipSampleNodeKey || key == AnimationBlendSampleNodeKey;
}

bool HasSyncProperties(StringView key) noexcept {
    return key == AnimationSyncNodeKey || key == AnimationClipNodeKey ||
           key == AnimationBlendNodeKey || IsSampleKey(key);
}

bool IsSyncValueKey(StringView key) noexcept {
    return key == AnimationSyncBetweenMarkersNodeKey || key == AnimationSyncMarkerPassedNodeKey ||
           key == AnimationSyncMarkerTimeNodeKey;
}

} // namespace

Result<void> AnimationGraphCompilation::CheckSync(uint32 index, bool& isValid) noexcept {
    const StringView key = nodes_[index].type->key;
    if (HasSyncProperties(key)) {
        return CheckSyncPlayback(index, isValid);
    }

    return IsSyncValueKey(key) ? CheckSyncValue(index, isValid) : Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckSyncPlayback(uint32 index, bool& isValid) noexcept {
    const AnimationNodeType& type = *nodes_[index].type;
    auto reader = OpenAnimationNodeProperties(type, PropertiesOf(index), allocator_);
    if (!reader) {
        return ReportUnless(reader.Error(), Code::InvalidProperties, index, Name(),
                            "The sync properties cannot be read");
    }

    // 읽지 못하거나 범위 밖인 값은 CheckSettings가 알린다.
    bool usesName = type.key == AnimationSyncNodeKey;
    if (!usesName) {
        const auto method = reader.Value().ReadInteger("syncMethod", 0);
        usesName = method && method.Value() == static_cast<int64>(AnimationSyncMethod::Group);
    }

    const auto group = reader.Value().ReadText("syncGroup");
    if (usesName && group && NameTextEquals(group.Value(), StringView())) {
        isValid = false;
        return Report(Code::EmptyName, index, Name(), "The sync group has no name");
    }

    if (usesName && group) {
        auto name = names_.TryIntern(group.Value());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = syncGroups_.FindOrAdd(name.Value(), uint32(index)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    const auto role = reader.Value().ReadInteger("syncRole", 0);
    if (IsSampleKey(type.key) && role && role.Value() >= 0 &&
        role.Value() < AnimationSyncRoleCount &&
        !CanSampleTakeSyncRole(static_cast<AnimationSyncRole>(role.Value()))) {
        isValid = false;
        return Report(Code::InvalidProperties, index, Name(),
                      "A sample cannot follow a sync group. Use a role that leads");
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckSyncValue(uint32 index, bool& isValid) noexcept {
    const AnimationNodeType& type = *nodes_[index].type;
    auto reader = OpenAnimationNodeProperties(type, PropertiesOf(index), allocator_);
    if (!reader) {
        return ReportUnless(reader.Error(), Code::InvalidProperties, index, Name(),
                            "The sync properties cannot be read");
    }

    const bool isBetween = type.key == AnimationSyncBetweenMarkersNodeKey;
    const StringView between[] = {"syncGroup", "previous", "next"};
    const StringView marker[] = {"syncGroup", "marker"};
    for (const StringView field :
         isBetween ? Span<const StringView>(between) : Span<const StringView>(marker)) {
        // 읽지 못한 값은 CheckSettings가 알린다.
        const auto text = reader.Value().ReadText(field);
        if (!text || !NameTextEquals(text.Value(), StringView())) {
            continue;
        }

        isValid = false;
        return Report(Code::EmptyName, index, Name(),
                      field == "syncGroup" ? StringView("The sync group has no name")
                                           : StringView("The sync marker has no name"));
    }

    return Result<void>::Success();
}

// 전이와 값 노드가 읽는 그룹 가운데 재생이 들어가지 않는 것이다. 게임의 노드가 들어갈 수 있어
// 오류로 하지 않는다. 그룹은 부르고 불린 그래프가 함께 쓰므로, 다른 그래프와 이어진 것이 보이면
// 알리지 않는다.
Result<void> AnimationGraphCompilation::CheckSyncGroups() noexcept {
    if (!inputPoses_.IsEmpty() || !calls_.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const uint32 index : reached_) {
        const AnimationNodeType& type = *nodes_[index].type;
        const bool isTransition = type.kind == AnimationNodeKind::StateTransition;
        if (!isTransition && !IsSyncValueKey(type.key)) {
            continue;
        }

        auto reader = OpenAnimationNodeProperties(type, PropertiesOf(index), allocator_);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        auto text = reader.Value().ReadText(isTransition ? "requiredSyncGroup" : "syncGroup");
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        auto name = names_.TryIntern(text.Value());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (name.Value().IsNone() || syncGroups_.Find(name.Value()) != nullptr) {
            continue;
        }

        if (auto warned =
                Warn(Code::UnknownSyncGroup, index,
                     "No clip or blend of this graph joins the sync group. This is fine if a "
                     "graph that calls this one does");
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
