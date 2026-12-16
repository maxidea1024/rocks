// World가 맡는 유효 WorldSettings 값이다(Docs/Design/WorldSettings 3.4.2·3.4.3절): 다시 읽기,
// 비정상 값 고치기와 Warning, 물리 장면에 중력 넘기기.
#include "WorldInternal.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <string.h>

namespace rocks {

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

    // 시간 값은 비유한 판정이 먼저(필드 기본), 그다음 음수 판정(0 — UE PostLoad)이다. max 프레임
    // 시간은 NaN만 기본이고 무한은 부호를 따른다: +∞는 자르지 않음, −∞는 음수라 0.
    auto time = [this](usize field, double value, double fallback, bool infinityAllowed) noexcept {
        const bool unusable = infinityAllowed ? math::IsNaN(value) : !math::IsFinite(value);
        if (unusable) {
            return CheckSettingValue(field, value, true, fallback);
        }

        return CheckSettingValue(field, value, value < 0.0, 0.0);
    };
    next.minGlobalTimeDilation = time(NoteMinGlobalTimeDilation, next.minGlobalTimeDilation,
                                      DefaultMinGlobalTimeDilation, false);
    next.maxGlobalTimeDilation = time(NoteMaxGlobalTimeDilation, next.maxGlobalTimeDilation,
                                      DefaultMaxGlobalTimeDilation, false);
    next.minUndilatedFrameTime = time(NoteMinUndilatedFrameTime, next.minUndilatedFrameTime,
                                      DefaultMinUndilatedFrameTime, false);
    next.maxUndilatedFrameTime = time(NoteMaxUndilatedFrameTime, next.maxUndilatedFrameTime,
                                      DefaultMaxUndilatedFrameTime, true);

    const double previousGravityZ = settingsValues_.gravityZ;
    settingsValues_ = next;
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
    for (SettingsNote& note : settingsNotes_) {
        note = SettingsNote{};
    }
}

} // namespace rocks
