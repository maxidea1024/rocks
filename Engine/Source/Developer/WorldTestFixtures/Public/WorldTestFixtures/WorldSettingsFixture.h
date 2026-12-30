#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <World/World.h>
#include <World/WorldSettings.h>

namespace rocks::world_fixture {

// 필드가 있는 WorldSettings 파생 fixture다(Docs/Design/WorldSettings 2.5·2.6절 — 프로젝트 클래스
// 설정, 편집 수리의 클래스 바꾸기가 FieldId로 값을 옮기는지 본다).
ROCKS_CLASS()
class ArenaWorldSettings : public WorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit ArenaWorldSettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
    }

    ROCKS_PROPERTY() int32 rounds = 3;
};

// ArenaWorldSettings의 파생 fixture다(편집 수리가 Arena로 바꿀 때 rounds는 옮기고 moonlight는
// 버린 필드로 센다).
ROCKS_CLASS()
class ArenaNightWorldSettings final : public ArenaWorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit ArenaNightWorldSettings(Allocator& allocator) noexcept
        : ArenaWorldSettings(allocator) {
    }

    ROCKS_PROPERTY() float moonlight = 0.0f;
};

// 유효 WorldSettings를 hook에서 읽어 두는 Actor fixture다(주 편입은 WorldSettings를 먼저 생성
// 마치므로 OnAwake에서 맵의 것이 보이고, 전체 정리의 OnDestroy에서도 null이 아니다 — Docs/Design/
// WorldSettings 2.4절).
ROCKS_CLASS()
class SettingsProbeActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit SettingsProbeActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        awakeSettings = GetWorld().WorldSettingsActor();
        return Result<void>::Success();
    }

    void OnDestroy(EndPlayReason) noexcept override {
        if (destroySink != nullptr) {
            *destroySink = GetWorld().WorldSettingsActor();
        }
    }

    // 반사 밖 시험 값이다: OnAwake가 본 유효 WorldSettings, OnDestroy가 본 것을 쓸 곳(시험 소유).
    ROCKS_NATIVE() ObjectHandle awakeSettings;
    ROCKS_NATIVE() ObjectHandle* destroySink = nullptr;
};

// 정리 hook에서 유효 WorldSettings를 읽어 두는 WorldSettings 파생 fixture다(전체 정리는 주
// Level의 것을 persistent 것보다 먼저 정리하므로 그 OnDestroy는 persistent 것을 본다 — Docs/
// Design/WorldSettings 2.4절).
ROCKS_CLASS()
class SettingsProbeWorldSettings final : public WorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit SettingsProbeWorldSettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
    }

    void OnDestroy(EndPlayReason) noexcept override {
        if (destroySink != nullptr) {
            *destroySink = GetWorld().WorldSettingsActor();
        }
    }

    // 반사 밖 시험 값이다: OnDestroy가 본 유효 WorldSettings를 쓸 곳(시험 소유).
    ROCKS_NATIVE() ObjectHandle* destroySink = nullptr;
};

// EditorOnly 필드가 있는 WorldSettings 파생 fixture다(쿠킹 본문에서 그 필드가 빠지는지 — Docs/
// Design/WorldSettings 6.4절 WT2, 굽기 설정 필드(IG3)가 생기기 전).
ROCKS_CLASS()
class EditorNoteWorldSettings final : public WorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorNoteWorldSettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집기 전용 값이다(쿠킹이 뺀다).
    ROCKS_PROPERTY(EditorOnly) int32 editorNote = 0;
#endif
    // 게임에도 남는 값이다.
    ROCKS_PROPERTY() int32 gameValue = 0;
};

// SignalWorldSettings 생성자가 받은 allocator에 생성을 알리는 할당 tag다(시험 allocator가 이 tag를
// 보면 다음 할당을 실패시킨다 — 일반 allocator는 1 byte를 주고 생성자가 곧 놓는다).
inline constexpr uint32 WorldSettingsConstructedTag = 0x57534354u;

// 생성될 때 받은 allocator(World registry의 것)에 WorldSettingsConstructedTag 할당으로 생성을
// 알리는 WorldSettings 파생 fixture다(편집 열기 수리가 새 WorldSettings를 만든 바로 뒤의 할당
// 실패를 결정적으로 만든다 — Docs/Design/WorldSettings 6.4절 WT2 수리 실패).
ROCKS_CLASS()
class SignalWorldSettings final : public WorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit SignalWorldSettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
        if (auto signal = allocator.Allocate(1, 1, WorldSettingsConstructedTag); signal) {
            (void)allocator.Deallocate(signal.Value());
        }
    }
};

// 추상 WorldSettings 파생 fixture다(설정 클래스·WorldDesc::worldSettingsType 거부).
ROCKS_CLASS(Abstract)
class AbstractWorldSettings : public WorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit AbstractWorldSettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
    }
};

} // namespace rocks::world_fixture
