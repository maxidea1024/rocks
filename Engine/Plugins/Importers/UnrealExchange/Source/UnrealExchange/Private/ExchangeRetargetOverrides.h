#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetGameValueKind.h>
#include <PoseRetarget/RetargetProfile.h>

#include "ExchangeRetargetOp.h"

// UE의 프로필과 오버라이드가 바꾸는 칸을 RetargetProfile의 줄로 적는다(Docs/Design/UnrealExchange
// 26.5절). UnrealExchange 모듈 안에서만 쓴다.
namespace rocks::exchange_detail {

// UE FRetargetVariableContainer의 변수 하나다.
struct ExchangeRetargetVariable {
    Name name;
    RetargetGameValueKind kind = RetargetGameValueKind::Number;
    // 회전이 FRotator인지 FQuat인지 견주는 종류다.
    ExchangeField::Kind type = ExchangeField::Kind::Float;
    // 기본값이다.
    JsonValue value;
};

// 바꾸는 칸이 op의 어디에 있는지다.
struct ExchangeRetargetPlace {
    enum class Area : uint8 {
        Shared,
        Settings,
        Row,
        Toe
    };

    Area area = Area::Shared;
    // 새 값을 가진 op에서의 줄이다.
    usize row = 0;
    // 에셋의 step에서의 줄(Row)이나 발가락(Toe)이다. 사슬의 줄은 이름으로 찾으므로 보지 않는다.
    usize target = 0;
};

// 매 프레임 바꾸는 칸의 소스다. 둘 다 없으면 고정값이다.
struct ExchangeRetargetBinding {
    Name curve;
    const ExchangeRetargetVariable* variable = nullptr;

    bool IsSet() const noexcept {
        return curve != Name{} || variable != nullptr;
    }
};

// 스레드: Registry의 소유 스레드 전용이다.
class ExchangeRetargetOverrideWriter {
public:
    // ops는 에셋의 op이고 states는 프로필이 켜졌을 때의 op이다. 같은 차례고, 둘 다 값을 바꾸지
    // 않는다. asset과 함께 이 객체보다 오래 살아야 한다. detail은 경고의 번호다.
    ExchangeRetargetOverrideWriter(ExchangeMeshContext& context, StringView asset,
                                   Span<ExchangeRetargetOp> ops, Span<ExchangeRetargetOp> states,
                                   uint64 detail) noexcept
        : context_(context), asset_(asset), ops_(ops), states_(states), detail_(detail) {
    }

    // states[op]의 칸 field의 값을 profile의 줄로 적는다. hasValue가 거짓이면 이음만 적는다.
    // binding은 UE도 받는 것(TakesInUnreal)이어야 한다. Rocks가 이을 수 없는 칸이면 경고하고 값만
    // 적는다. 오류: OutOfMemory.
    Result<void> Add(usize op, const ExchangeRetargetPlace& place, const ExchangeField& field,
                     bool hasValue, const ExchangeRetargetBinding& binding,
                     RetargetProfile& profile) noexcept;

    // UE가 binding의 값을 field에 쓰면 참이다. 종류가 다르면 UE는 아무것도 쓰지 않는다. 크기가 같은
    // 다른 종류는 뜻 없는 값이 되므로 받지 않는 것으로 본다.
    static bool TakesInUnreal(const ExchangeField& field,
                              const ExchangeRetargetBinding& binding) noexcept;

    // 목표 op의 켜짐을 바꾼 뒤에 부른다. 그 op이 끄는 사슬의 IK를 다시 적는다.
    Result<void> AddGoalSwitches(usize op, RetargetProfile& profile) noexcept;

    // 설정의 칸을 ops[op]의 값으로 채운다. 읽지 못한 칸이 바뀐 것으로 보이지 않게 한다. 줄은 두지
    // 않는다.
    Result<void> CopySettings(usize op, ExchangeRetargetOp& changed) noexcept;

    // states[op]이 ops[op]과 다른 칸을 모두 적는다. 줄은 사슬의 이름으로 견준다. 에셋에 없는 줄과
    // 수가 다른 목록은 경고하고 넘어간다. 사슬의 IK를 켜는지는 op 여럿이 정하므로
    // AddIkDifferences가 적는다.
    Result<void> AddDifferences(usize op, RetargetProfile& profile) noexcept;

    // IK op의 사슬 가운데 켜짐이 달라지는 것을 적는다. states가 모두 정해진 뒤에 부른다.
    Result<void> AddIkDifferences(usize op, RetargetProfile& profile) noexcept;

    // 옮기지 못하는 값을 알린다. key는 입력의 문서를 가리켜야 한다.
    Result<void> Warn(usize op, StringView key, StringView reason) noexcept;

private:
    struct Line;

    // 값이 여러 칸에서 나오는 칸(*로 시작하는 경로)을 적는다.
    Result<void> AddDerived(usize op, const ExchangeRetargetPlace& place,
                            const ExchangeField& field, bool hasValue,
                            const ExchangeRetargetBinding& binding,
                            RetargetProfile& profile) noexcept;
    Result<void> AddIkEnabled(usize op, usize row, StringView key,
                              const ExchangeRetargetBinding& binding,
                              RetargetProfile& profile) noexcept;
    Result<void> AddGoalAlpha(usize op, usize row, StringView key,
                              const ExchangeRetargetBinding& binding,
                              RetargetProfile& profile) noexcept;
    // states에서 ik가 chain의 목표를 푸는지다. skipped번째 op이 정하는 것은 뺀다.
    bool IsIkEnabled(Span<const ExchangeRetargetOp> states, usize ik, Name chain,
                     usize skipped) const noexcept;
    // 값과 이음을 적는다. isEnabled처럼 줄이 하나인 참·거짓이다.
    Result<void> AddFlag(const Line& line, bool value, bool isOnlySource, StringView key, usize op,
                         const ExchangeRetargetBinding& binding, RetargetProfile& profile) noexcept;
    Result<void> AddNumber(const Line& line, float value, RetargetProfile& profile) noexcept;
    Result<void> AddValue(const Line& line, const ExchangeField& field,
                          RetargetProfile& profile) noexcept;
    Result<void> Append(const Line& line, StringView suffix, StringView value,
                        RetargetProfile& profile) noexcept;
    Result<void> CompareFields(usize op, const ExchangeRetargetPlace& place,
                               Span<const ExchangeField> before, Span<const ExchangeField> after,
                               RetargetProfile& profile) noexcept;
    Result<void> CompareRow(usize op, usize baseRow, usize row, RetargetProfile& profile) noexcept;

    ExchangeMeshContext& context_;
    StringView asset_;
    Span<ExchangeRetargetOp> ops_;
    Span<ExchangeRetargetOp> states_;
    uint64 detail_;
};

} // namespace rocks::exchange_detail
