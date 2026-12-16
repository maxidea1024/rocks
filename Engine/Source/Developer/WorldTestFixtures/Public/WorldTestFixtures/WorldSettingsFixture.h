#pragma once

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

// 추상 WorldSettings 파생 fixture다(설정 클래스·WorldDesc::worldSettingsType 거부).
ROCKS_CLASS(Abstract)
class AbstractWorldSettings : public WorldSettings {
    ROCKS_GENERATED_BODY()

public:
    explicit AbstractWorldSettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
    }
};

} // namespace rocks::world_fixture
