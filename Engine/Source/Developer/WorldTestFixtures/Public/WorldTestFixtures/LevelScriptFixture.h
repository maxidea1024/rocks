#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <World/LevelScript.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SoftEntityId.h>
#include <World/World.h>

namespace rocks::world_fixture {

// 레벨 스크립트 시험의 수명 순서 기록이다(Docs/Design/LevelScript 11.11절 — 시험이 소유하고
// fixture Actor가 hook마다 한 줄씩 적는다).
struct LevelScriptTrace {
    // hook 종류다.
    enum class Event : uint8 {
        Awake,
        Enable,
        Start,
        Disable,
        Destroy,
    };

    struct Entry {
        ObjectHandle actor;
        Event event = Event::Awake;
    };

    static constexpr usize Capacity = 64;
    static constexpr usize NotFound = NumericLimits<usize>::Max();

    void Add(ObjectHandle actor, Event event) noexcept {
        if (count < Capacity) {
            entries[count].actor = actor;
            entries[count].event = event;
            ++count;
        }
    }

    // actor의 event가 처음 적힌 자리다(없으면 NotFound).
    usize Find(ObjectHandle actor, Event event) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (entries[index].actor == actor && entries[index].event == event) {
                return index;
            }
        }

        return NotFound;
    }

    Entry entries[Capacity];
    usize count = 0;
};

// 수명 hook을 기록하는 배치 Actor fixture다.
ROCKS_CLASS()
class TraceActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TraceActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        Record(LevelScriptTrace::Event::Awake);
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        Record(LevelScriptTrace::Event::Enable);
    }

    void OnStart() noexcept override {
        Record(LevelScriptTrace::Event::Start);
    }

    void OnDisable() noexcept override {
        Record(LevelScriptTrace::Event::Disable);
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record(LevelScriptTrace::Event::Destroy);
    }

    // 반사 밖 시험 값이다: 기록할 곳(시험 소유, 편입 전에 정한다).
    ROCKS_NATIVE() LevelScriptTrace* trace = nullptr;

private:
    void Record(LevelScriptTrace::Event event) noexcept {
        if (trace != nullptr) {
            trace->Add(Handle(), event);
        }
    }
};

// 수명 hook을 기록하는 레벨 스크립트 fixture다. OnEnable 때 같은 Level의 TraceActor 가운데 켜진
// 수를 적고, failAwake면 OnAwake가 실패한다.
ROCKS_CLASS()
class TraceLevelScript final : public LevelScript {
    ROCKS_GENERATED_BODY()

public:
    explicit TraceLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        Record(LevelScriptTrace::Event::Awake);
        if (failAwake) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        Record(LevelScriptTrace::Event::Enable);
        if (trace == nullptr) {
            return;
        }

        enabledSeen = 0;
        for (usize index = 0; index < trace->count; ++index) {
            if (trace->entries[index].event == LevelScriptTrace::Event::Enable &&
                trace->entries[index].actor != Handle()) {
                ++enabledSeen;
            }
        }
    }

    void OnStart() noexcept override {
        Record(LevelScriptTrace::Event::Start);
    }

    void OnDisable() noexcept override {
        Record(LevelScriptTrace::Event::Disable);
    }

    void OnDestroy(EndPlayReason) noexcept override {
        Record(LevelScriptTrace::Event::Destroy);
    }

    // 반사 밖 시험 값이다: 기록할 곳, OnAwake 실패 여부, OnEnable 때 앞서 켜진 Actor 수.
    ROCKS_NATIVE() LevelScriptTrace* trace = nullptr;
    ROCKS_NATIVE() bool failAwake = false;
    ROCKS_NATIVE() uint32 enabledSeen = 0;

private:
    void Record(LevelScriptTrace::Event event) noexcept {
        if (trace != nullptr) {
            trace->Add(Handle(), event);
        }
    }
};

// 아무 hook도 없는 레벨 스크립트 파생 fixture다(바꾸기 시험의 둘째 클래스).
ROCKS_CLASS()
class PlainLevelScript final : public LevelScript {
    ROCKS_GENERATED_BODY()

public:
    explicit PlainLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }
};

// 추상 레벨 스크립트 fixture다(SetLevelScript 거부).
ROCKS_CLASS(Abstract)
class AbstractLevelScript : public LevelScript {
    ROCKS_GENERATED_BODY()

public:
    explicit AbstractLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }
};

// 선언 subobject에 충돌체가 있는 레벨 스크립트 fixture다(LevelScriptCollider — LD18. Sparks는
// 컴파일이 막고 C++은 World의 만들기 경로가 막는다).
ROCKS_CLASS()
class ColliderLevelScript final : public LevelScript {
    ROCKS_GENERATED_BODY()

public:
    explicit ColliderLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {
    }

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SphereComponent> sensor;
};

// SoftEntityId 필드를 가진 레벨 스크립트 fixture다(저장 검증 LD6 — 같은 Level Actor만 가리킨다,
// Docs/Design/LevelScript 11.8절). editorTarget은 쿠킹 구성에서 보지 않는 EditorOnly 필드다.
ROCKS_CLASS()
class LinkedLevelScript final : public LevelScript {
    ROCKS_GENERATED_BODY()

public:
    explicit LinkedLevelScript(Allocator& allocator) noexcept
        : LevelScript(allocator),
#if ROCKS_WITH_EDITOR_DATA
          editorTarget(allocator),
#endif
          target(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) SoftEntityId editorTarget;
#endif
    ROCKS_PROPERTY() SoftEntityId target;
};

// 레벨 스크립트 저장 검증 시험의 EditorOnly 클래스 Component다(Docs/Design/LevelScript 11.8절 —
// 쿠킹 구성에 없으므로 쿠킹 검사는 그 SoftEntityId 값을 보지 않는다).
ROCKS_CLASS(EditorOnly)
class EditorLinkComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorLinkComponent(Allocator& allocator) noexcept
        : Component(allocator), target(allocator) {
    }

    ROCKS_PROPERTY() SoftEntityId target;
};

} // namespace rocks::world_fixture
