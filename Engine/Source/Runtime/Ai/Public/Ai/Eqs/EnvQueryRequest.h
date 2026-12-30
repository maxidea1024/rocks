#pragma once

#include <Ai/Eqs/EnvNamedValue.h>
#include <Ai/Eqs/EnvQueryParamValue.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 질의 실행 요청이다(UE FEnvQueryRequest — Docs/Design/AiRuntime 11.9절). template·주인·이름 있는
// 매개변수를 담고 Execute가 World의 EnvQueryManager에 넘긴다.
//
// 사용 예:
//   EnvQueryRequest request(allocator, queryTemplate, pawn);
//   (void)request.SetFloatParam(radiusName, 750.0f);
//   const int32 id = request.Execute(world, EnvQueryRunMode::SingleResult, Move(onFinished));
class ROCKS_AI_API EnvQueryRequest {
public:
    struct NamedParam {
        Name name;
        EnvQueryParamValue value;
    };

    EnvQueryRequest(Allocator& allocator, SharedPtr<const EnvQueryTemplate> query,
                    ObjectHandle owner) noexcept
        : query_(Move(query)), owner_(owner), params_(allocator) {
    }

    // 매개변수를 넣는다(같은 이름은 덮는다 — UE TMap Add). 오류: 할당 실패.
    Result<void> SetFloatParam(Name name, float value) noexcept;
    Result<void> SetIntParam(Name name, int32 value) noexcept;
    Result<void> SetBoolParam(Name name, bool value) noexcept;
    // EnvNamedValue의 형식대로 넣는다(Int는 버림 정수, Bool은 0보다 큼 — UE SetNamedParam은 float
    // 그대로였다, AID68).
    Result<void> SetNamedParam(const EnvNamedValue& param) noexcept;
    Result<void> SetNamedParams(Span<const EnvNamedValue> params) noexcept;

    // world의 EnvQueryManager로 질의를 시작하고 id를 돌려준다(UE Execute). 주인이 null이면 Warning
    // `Unknown owner of request: {Query}`, manager가 없으면 Warning `Missing EQS manager!` 뒤
    // EnvQueryInvalidId다.
    int32 Execute(World& world, EnvQueryRunMode mode,
                  EnvQueryFinishedDelegate finished) const noexcept;

    const SharedPtr<const EnvQueryTemplate>& Query() const noexcept {
        return query_;
    }

    ObjectHandle Owner() const noexcept {
        return owner_;
    }

    Span<const NamedParam> Params() const noexcept {
        return params_.View();
    }

private:
    Result<void> SetParam(Name name, EnvQueryParamValue value) noexcept;

    SharedPtr<const EnvQueryTemplate> query_;
    ObjectHandle owner_;
    Array<NamedParam> params_;
};

} // namespace rocks
