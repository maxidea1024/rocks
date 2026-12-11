#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <string.h>
#include "PrefabOpenTestScene.h"

// 편집기 층 인스턴스 시험의 공용 장면·도우미다(Docs/Design/Prefab/14-Pf6e3AddedNested.ko.md
// 15.29.15·15.29.20절 — PrefabLayeredOpenTests.cpp·PrefabNestedEditTests.cpp가 함께 쓴다): 층 G로
// 쓰는 Duo prefab과 Pair 저장, 층 원점, NestedInstance 추가 노드, 층 노드 찾기, score·Component
// 도우미, 수집 guids fill, 로그 문구 세기.
namespace rocks::prefab_placement_test::layered_test {

using namespace save_test;
using namespace open_test;

// 추가 중첩 G로 쓰는 두 Actor prefab이다(sub = root 있는 SubobjectActor, extra = SaveActor).
inline constexpr uint64 DuoId = 5744;
inline constexpr const char* DuoPath = "/Game/Prefabs/Duo";
// 추가 중첩 G의 NodeGuid다.
inline constexpr Guid LayerNode{0x4c415945ull, 1};
// 층 노드에 붙인 추가 Component의 NodeGuid다.
inline constexpr Guid AttachedNode{0x41545443ull, 1};
// 층 extra에 쓴 score다.
inline constexpr int32 LayerScore = 17;

// Pair(holder·target)와 Duo(sub·extra) prefab의 NodeGuid다.
struct Authored {
    Guid holder;
    Guid target;
    Guid sub;
    Guid extra;
};

// 저장 World에 Pair·Duo 본문을 저장한다(PairId·DuoId 패키지).
inline bool AuthorPairAndDuo(SaveScene& save, Authored& out) noexcept {
    if (!save.NewPrefab(PairId, PairPath) || !save.NewPrefab(DuoId, DuoPath)) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle holder = save.Spawn<SaveActor>();
    const ObjectHandle target = save.Spawn<SaveActor>();
    const ObjectHandle sub = save.Spawn<SubobjectActor>();
    const ObjectHandle extra = save.Spawn<SaveActor>();
    const ObjectHandle pair[] = {holder, target};
    const ObjectHandle duo[] = {sub, extra};
    if (!save.Save(MakePrefabBodySaveInput(pair), PairId) ||
        !save.Save(MakePrefabBodySaveInput(duo), DuoId)) {
        return false;
    }

    out = Authored{EntityOf(world, holder), EntityOf(world, target), EntityOf(world, sub),
                   EntityOf(world, extra)};
    return true;
}

// G 원점이다(항등이 아닌 회전·이동).
inline Transform LayerAt() noexcept {
    return Yawed(NestedYawRadians, At(FirstX, SecondY, 0.0));
}

// set 끝에 NestedInstance 추가 노드(G = node)를 더한다.
inline void AddNestedNode(PrefabOverrideSet& set, Guid node, uint64 prefab,
                          const Transform& at) noexcept {
    PrefabNodeAddress address(set.addresses.GetAllocator());
    address.node = node;
    PrefabAddedNode added(set.added.GetAllocator());
    added.kind = PrefabAddedNodeKind::NestedInstance;
    added.prefab.asset = FixedId(prefab);
    added.transform = at;
    REQUIRE(set.addresses.TryPushBack(Move(address)));
    REQUIRE(set.added.TryPushBack(Move(added)));
}

// Duo를 G로 더 둔 집합으로 base 원형을 instance로 추적 spawn한다(층 원형).
inline Result<PrefabInstanceId> PlaceLayered(SaveScene& save, Guid instance, uint64 base,
                                             const Transform& at = Transform{}) noexcept {
    PrefabOverrideSet set(save.scene.env.allocator);
    AddNestedNode(set, LayerNode, DuoId, LayerAt());
    return save.Place(instance, base, at, &set);
}

// 층 [layer] 노드 node의 handle이다.
inline Result<ObjectHandle> LayerNodeOf(PrefabWorld& prefabs, PrefabInstanceId id, Guid node,
                                        Guid layer = LayerNode) noexcept {
    const Guid step[] = {layer};
    return FindPrefabNode(prefabs, id, Span<const Guid>(step, 1), node);
}

// set에서 경로가 [G]인 원형 노드 주소를 가진 값 항목 수다.
inline usize LayerValues(const PrefabOverrideSet& set) noexcept {
    usize count = 0;
    for (const PrefabValueOverride& value : set.values) {
        const PrefabNodeAddress& address = set.addresses[value.address - 1];
        count += address.instancePath.Size() == 1 && address.instancePath[0] == LayerNode ? 1 : 0;
    }

    return count;
}

// actor가 component를 Component로 가지는가.
inline bool OwnsComponent(World& world, ObjectHandle actor, ObjectHandle component) noexcept {
    auto owns = world.With<Actor>(actor, [&](Actor& owner) noexcept {
        for (const ObjectHandle candidate : owner.Components()) {
            if (candidate == component) {
                return true;
            }
        }

        return false;
    });
    return owns && owns.Value();
}

inline int32 ScoreOf(World& world, ObjectHandle actor) noexcept {
    auto score =
        world.With<SaveActor>(actor, [](SaveActor& value) noexcept { return value.score; });
    CHECK(score);
    return score ? score.Value() : -1;
}

inline bool SetScore(World& world, ObjectHandle actor, int32 value) noexcept {
    return world.With<SaveActor>(actor, [&](SaveActor& saved) noexcept { saved.score = value; })
        .IsOk();
}

// 새 추가 노드 handle 하나에 NodeGuid를 주는 수집 fill이다.
struct GuidFill {
    PrefabInstanceId instance;
    ObjectHandle handle;
    Guid node;

    static Result<Guid> Lookup(ObjectHandle asked, void* user) noexcept {
        const auto* self = static_cast<const GuidFill*>(user);
        return Result<Guid>::Success(asked == self->handle ? self->node : Guid{});
    }

    static Result<void> Fill(PrefabInstanceId id, const PrefabInstanceRecord&,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<GuidFill*>(user);
        if (id == self->instance) {
            input.guids = PrefabNodeGuids{&GuidFill::Lookup, self};
        }

        return Result<void>::Success();
    }

    PrefabPlacementInputs Inputs() noexcept {
        return PrefabPlacementInputs{&GuidFill::Fill, this};
    }
};

// 메시지에 needle이 든 로그 수를 센다.
class NeedleCounter final : public RuntimeLogSink {
public:
    explicit NeedleCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 count = 0;
};

// 시험 하나 동안 로그를 NeedleCounter로 모은다.
struct LogCount {
    explicit LogCount(const char* needle) noexcept
        : counter(needle), logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    NeedleCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

} // namespace rocks::prefab_placement_test::layered_test
