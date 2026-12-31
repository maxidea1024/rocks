// World가 맡는 유효 WorldSettings 값이다(Docs/Design/WorldSettings 3.4.2·3.4.3·3.4.5절): 다시
// 읽기, 비정상 값 고치기와 Warning, 물리 장면에 중력·게임 시계에 프레임 시간 범위 넘기기, 배율
// setter.
#include "WorldInternal.h"

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <World/WorldBoundsSettings.h>
#include <World/WorldLog.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <string.h>

namespace rocks {

namespace world_bounds_settings {

constinit CVar<bool> DisableChecksVar =
    cvar::Var("world.bounds.disable_checks", false)
        .Help("Ignores all world bounds checks when true (UE WorldBounds.DisableChecks).");

} // namespace world_bounds_settings

namespace {

// Warning 기억 칸 번호와 로그 이름이다(World::SettingsNoteFields와 수가 같다).
enum SettingsNoteField : usize {
    NoteKillZ,
    NoteGlobalGravityZ,
    NoteMinGlobalTimeDilation,
    NoteMaxGlobalTimeDilation,
    NoteMinUndilatedFrameTime,
    NoteMaxUndilatedFrameTime,
    NoteFieldCount,
};

constexpr const char* NoteFieldNames[NoteFieldCount] = {
    "killZ",
    "globalGravityZ",
    "minGlobalTimeDilation",
    "maxGlobalTimeDilation",
    "minUndilatedFrameTime",
    "maxUndilatedFrameTime",
};

uint64 BitsOf(double value) noexcept {
    uint64 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// 유효 WorldSettings에서 읽은 그대로의 값이다(고치기 전).
struct RawSettings {
    WorldSettingsValues values;
    bool overrideWorldGravity = false;
    double globalGravityZ = 0.0;
};

} // namespace

Result<void> RegisterWorldBoundsSettings(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("world");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(world_bounds_settings::DisableChecksVar);
}

bool World::AreWorldBoundsChecksEnabled() const noexcept {
    if (!settingsValues_.enableWorldBoundsChecks) {
        return false;
    }

    // 설정 문맥이 없는 World(시험·도구)에는 CVar가 없다 — CVar 기본값(끄지 않음)대로 검사 켬이다.
    if (Settings() == nullptr) {
        return true;
    }

    return !world_bounds_settings::DisableChecksVar.Get(CVarScope());
}

void World::RefreshWorldSettingsValues() noexcept {
    RefreshSettingsValues(false);
}

void World::RefreshSettingsValues(bool sceneAttached) noexcept {
    static_assert(static_cast<usize>(NoteFieldCount) == SettingsNoteFields);
    RawSettings raw;
    const ObjectHandle settings = WorldSettingsActor();
    if (!settings.IsNull()) {
        auto read = With<WorldSettings>(settings, [&raw](WorldSettings& value) noexcept {
            raw.values.enableWorldBoundsChecks = value.enableWorldBoundsChecks;
            raw.values.killZ = value.killZ;
            raw.overrideWorldGravity = value.overrideWorldGravity;
            raw.globalGravityZ = value.globalGravityZ;
            raw.values.minGlobalTimeDilation = value.minGlobalTimeDilation;
            raw.values.maxGlobalTimeDilation = value.maxGlobalTimeDilation;
            raw.values.minUndilatedFrameTime = value.minUndilatedFrameTime;
            raw.values.maxUndilatedFrameTime = value.maxUndilatedFrameTime;
            raw.values.enableAiSystem = value.enableAiSystem;
        });
        if (!read) {
            // 유효 것은 살아 있는 WorldSettings라 빌리기가 실패하지 않는다(계약 위반). 실패하면
            // 맡던 값을 둔다(기본값으로 조용히 바꾸지 않는다). 접점을 꽂는 때면 새 장면도 맡던
            // 중력을 받는다 — override 여부를 읽을 수 없어 장면 기본으로 다시 계산하지 않는다.
            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "WorldSettings #{Slot} could not be read ({Error}); keeping values",
                       settings.slot, ErrorCodeName(read.Error()));
            if (sceneAttached && physicsScene_ != nullptr) {
                physicsScene_->SetGravityZ(settingsValues_.gravityZ);
            }

            return;
        }
    }

    WorldSettingsValues next = raw.values;
    next.killZ =
        CheckSettingValue(NoteKillZ, next.killZ, !math::IsFinite(next.killZ), DefaultKillZ);
    // 프로젝트 기본 중력은 물리 장면 설정 값이다(장면이 적용 중인 값은 읽지 않는다 — 3.4.3절).
    const double projectGravityZ =
        physicsScene_ != nullptr ? physicsScene_->DefaultGravityZ() : DefaultGravityZ;
    if (raw.overrideWorldGravity) {
        next.gravityZ = CheckSettingValue(NoteGlobalGravityZ, raw.globalGravityZ,
                                          !math::IsFinite(raw.globalGravityZ), 0.0);
    } else {
        // override가 꺼져 있으면 globalGravityZ를 읽지 않는다(Warning도 없다).
        settingsNotes_[NoteGlobalGravityZ].active = false;
        next.gravityZ = projectGravityZ;
    }

    // 시간 값은 비유한 판정이 먼저(필드 기본), 그다음 음수 판정(0 — UE PostLoad), 그다음 상한
    // 판정(upper — 최소 프레임 시간만, 게임 시계 상한)이다. max 프레임 시간은 NaN만 기본이고 무한은
    // 부호를 따른다: +∞는 자르지 않음, −∞는 음수라 0. 판정마다 Warning 칸 하나를 쓴다.
    auto time = [this](usize field, double value, double fallback, bool infinityAllowed,
                       double upper) noexcept {
        const bool unusable = infinityAllowed ? math::IsNaN(value) : !math::IsFinite(value);
        if (unusable) {
            return CheckSettingValue(field, value, true, fallback);
        }

        if (value < 0.0) {
            return CheckSettingValue(field, value, true, 0.0);
        }

        return CheckSettingValue(field, value, value > upper, upper);
    };
    const double noUpper = platform::PlatformMath::Infinity<double>();
    next.minGlobalTimeDilation = time(NoteMinGlobalTimeDilation, next.minGlobalTimeDilation,
                                      DefaultMinGlobalTimeDilation, false, noUpper);
    next.maxGlobalTimeDilation = time(NoteMaxGlobalTimeDilation, next.maxGlobalTimeDilation,
                                      DefaultMaxGlobalTimeDilation, false, noUpper);
    next.minUndilatedFrameTime =
        time(NoteMinUndilatedFrameTime, next.minUndilatedFrameTime, DefaultMinUndilatedFrameTime,
             false, GameClock::MaxGameFrameMinSeconds);
    next.maxUndilatedFrameTime = time(NoteMaxUndilatedFrameTime, next.maxUndilatedFrameTime,
                                      DefaultMaxUndilatedFrameTime, true, noUpper);

    // AI 스위치는 플레이 중에 고정한다(3.5절 — 편집 World는 바로 따른다).
    if (kind_ != WorldKind::Editor && state_ == WorldState::Playing &&
        settings == settingsValuesSource_) {
        next.enableAiSystem = settingsValues_.enableAiSystem;
    }

    settingsValuesSource_ = settings;
    const double previousGravityZ = settingsValues_.gravityZ;
    settingsValues_ = next;
    ApplyFrameTimeRange();
    // 장면은 다음 step부터 쓴다. 값이 바뀔 때와 접점을 꽂을 때만 넘긴다(3.4.3절).
    if (physicsScene_ != nullptr && (sceneAttached || next.gravityZ != previousGravityZ)) {
        physicsScene_->SetGravityZ(next.gravityZ);
    }
}

double World::CheckSettingValue(usize field, double value, bool invalid,
                                double replacement) noexcept {
    SettingsNote& note = settingsNotes_[field];
    if (!invalid) {
        note.active = false;
        return value;
    }

    const uint64 bits = BitsOf(value);
    if (!note.active || note.bits != bits) {
        note.active = true;
        note.bits = bits;
        LogContextScope context("World", Name());
        Log::Warning(LogWorld, "WorldSettings {Field} value {Value} is invalid; using {Used}",
                     StringView(NoteFieldNames[field]), value, replacement);
    }

    return replacement;
}

void World::ResetSettingsValues() noexcept {
    settingsValues_ = WorldSettingsValues{};
    settingsValuesSource_ = {};
    for (SettingsNote& note : settingsNotes_) {
        note = SettingsNote{};
    }

    ApplyFrameTimeRange();
}

void World::ApplyFrameTimeRange() noexcept {
    // 다시 읽은 값은 이미 시계가 받는 범위다(비유한·음수·상한 정리 — 3.4.2절).
    const WorldSettingsValues& values = settingsValues_;
    if (auto applied = clock_.SetGameFrameTimeRange(values.minUndilatedFrameTime,
                                                    values.maxUndilatedFrameTime);
        !applied) {
        LogContextScope context("World", Name());
        Log::Error(LogWorld, "The game frame time range [{Min}, {Max}] was rejected: {Error}",
                   values.minUndilatedFrameTime, values.maxUndilatedFrameTime,
                   ErrorCodeName(applied.Error()));
    }
}

Result<double> World::SetTimeDilation(double dilation) noexcept {
    // UE AWorldSettings::SetTimeDilation(WorldSettings.cpp:345–349) — NaN은 거부한다(6.2절).
    if (math::IsNaN(dilation)) {
        return Result<double>::Failure(ErrorCode::InvalidArgument);
    }

    const double low = settingsValues_.minGlobalTimeDilation;
    const double high = settingsValues_.maxGlobalTimeDilation;
    // UE 5.8 FMath::Clamp = Max(Min(x, max), min) — min > max면 늘 min.
    const double capped = dilation < high ? dilation : high;
    double scale = low < capped ? capped : low;
    if (scale > GameClock::MaxTimeScale) {
        scale = GameClock::MaxTimeScale;
    }

    if (auto set = clock_.SetTimeScale(scale); !set) {
        return Result<double>::Failure(set.Error());
    }

    return Result<double>::Success(scale);
}

} // namespace rocks
