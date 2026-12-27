#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <PoseRetarget/RetargetProfile.h>

#include "ExchangeRetargetOverrides.h"

// UE 리타기터의 프로필(FRetargetProfile)과 오버라이드 묶음(FRetargetOverrideSet)을 읽는다
// (Docs/Design/UnrealExchange 26.5절). UnrealExchange 모듈 안에서만 쓴다.
namespace rocks::exchange_detail {

// 양쪽이 쓰는 리타깃 pose의 이름이다.
struct ExchangeRetargetPoseNames {
    Name source;
    Name target;
};

// 프로필이 바꾸는 바탕이다. 모두 읽는 동안 살아 있어야 한다.
struct ExchangeRetargetBase {
    StringView asset;
    Span<ExchangeRetargetOp> ops;
    Span<const ExchangeRetargetVariable> variables;
    AssetId targetRig;
    // 에셋이 고른 리타깃 pose다. pose op이 덮기 전의 것이다.
    ExchangeRetargetPoseNames poses;
};

// 스레드: Registry의 소유 스레드 전용이다.
class ExchangeRetargetProfileReader {
public:
    ExchangeRetargetProfileReader(ExchangeMeshContext& context,
                                  const ExchangeRetargetBase& base) noexcept
        : context_(context), base_(base) {
    }

    // data.profiles를 out 뒤에 더한다. current인 것을 처음부터 켠다. 오류: CorruptBundle /
    // CorruptData, OutOfMemory.
    Result<void> ReadProfiles(JsonValue profiles, Name current,
                              Array<RetargetProfile>& out) noexcept;

    // data.overrideSets를 out 뒤에 더한다. 오류는 위와 같다.
    Result<void> ReadOverrideSets(JsonValue sets, Array<RetargetProfile>& out) noexcept;

private:
    struct OpProfile;
    struct OverrideSet;

    // 프로필의 항목을 모두 읽고, 이 프로필이 켜졌을 때의 op을 states에 만든다.
    Result<void> ReadOpProfiles(JsonValue items, StringView place,
                                Array<ExchangeRetargetOp>& states,
                                RetargetProfile& profile) noexcept;
    // 항목의 설정을 읽어 op번째 op의 상태를 만든다. UE처럼 설정 전체를 바꾼다.
    Result<void> ReadState(usize op, const OpProfile& item, StringView place,
                           ExchangeRetargetOp& state) noexcept;
    // UE의 프로필은 사슬의 짝과 rig도 바꾼다. Rocks가 할 수 있는 만큼 state에 옮긴다.
    Result<void> ApplyChainMap(usize op, JsonValue settings, StringView place,
                               ExchangeRetargetOp& state) noexcept;
    Result<void> ApplyRig(usize op, JsonValue settings, ExchangeRetargetOp& state) noexcept;
    // 묶음 하나의 바꿈을 set.states 위에 모으며 profile에 적는다.
    Result<void> ReadOverrideSet(OverrideSet& set, StringView place,
                                 RetargetProfile& profile) noexcept;
    Result<void> ReadOpOverrides(JsonValue item, StringView place,
                                 Array<ExchangeRetargetOp>& states,
                                 RetargetProfile& profile) noexcept;
    Result<void> ReadChange(usize op, JsonValue item, StringView place,
                            Array<ExchangeRetargetOp>& states, RetargetProfile& profile) noexcept;
    // from의 op들을 바꾸기 전의 상태로 out에 둔다.
    Result<void> CopyStates(Span<const ExchangeRetargetOp> from,
                            Array<ExchangeRetargetOp>& out) noexcept;
    // op들이 states일 때 쓰는 pose다. pose op이 덮지 않으면 plain이다.
    ExchangeRetargetPoseNames ChosenPoses(Span<const ExchangeRetargetOp> states,
                                          const ExchangeRetargetPoseNames& plain) const noexcept;
    // 이름이 name인 op의 번호다. 없거나 뺀 op이면 최댓값이다.
    usize FindOp(Name name) const noexcept;
    ExchangeRetargetOverrideWriter MakeWriter(ExchangePoseRetargetRow row,
                                              Array<ExchangeRetargetOp>& states) noexcept;
    ExchangeFieldReader MakeReader(ExchangePoseRetargetRow row, StringView place) noexcept;
    // 어느 op에도 쓰이지 않는 항목을 알린다. op은 이름이나 종류다.
    Result<void> WarnUnusedItem(ExchangePoseRetargetRow row, StringView place,
                                StringView op) noexcept;

    ExchangeMeshContext& context_;
    const ExchangeRetargetBase& base_;
};

} // namespace rocks::exchange_detail
