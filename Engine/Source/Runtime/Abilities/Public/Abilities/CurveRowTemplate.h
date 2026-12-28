#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Curves/PlainCurve.h>
#include <Curves/TangentCurve.h>

namespace rocks {

class CurveTableAsset;

// 커브 테이블 행 하나의 읽기 전용 사본이다(Docs/Design/Abilities 3.4절). 에셋을 놓은 뒤에도 쓴다.
// 스레드: 불변이라 어느 스레드에서도 읽는다.
class ROCKS_ABILITIES_API CurveRowTemplate {
public:
    CurveRowTemplate() noexcept = default;
    CurveRowTemplate(const CurveRowTemplate&) = delete;
    CurveRowTemplate& operator=(const CurveRowTemplate&) = delete;

    // table의 행 row를 복사한다. 오류: 행이 없으면 NotFound, 할당 실패.
    static Result<SharedPtr<const CurveRowTemplate>> Copy(const CurveTableAsset& table, Name row,
                                                          Allocator& allocator) noexcept;

    float Evaluate(float time) const noexcept {
        return plain_.HasValue()     ? plain_.Value().Evaluate(time)
               : tangent_.HasValue() ? tangent_.Value().Evaluate(time)
                                     : 0.0f;
    }

private:
    // 둘 가운데 하나만 있다.
    Optional<PlainCurve> plain_;
    Optional<TangentCurve> tangent_;
};

} // namespace rocks
