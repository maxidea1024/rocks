#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

// 이름 하나의 값이다. isVector가 거짓이면 value.r만 쓴다(scalar 파라미터).
struct DynamicMaterialValue {
    Name name;
    LinearColor value;
    bool isVector = false;
};

// 실행 중 바꾼 머티리얼 파라미터 값의 목록이다(UE UMaterialInstanceDynamic의 ScalarParameterValues·
// VectorParameterValues — Docs/Design/MaterialSystem 9.6절 "월드 메시 컴포넌트의 동적 인스턴스").
// 값을 이름으로 쥐므로 머티리얼이 아직 로드되지 않았어도 적을 수 있다. 렌더 장면이 Version()으로
// 바뀐 것을 알고, 준비된 머티리얼의 파라미터 표에 이름으로 적용한다.
//
// 사용 예: MeshComponent::CreateDynamicMaterialInstance·SetMaterialScalar가 쓴다.
//
// 스레드: 소유 컴포넌트의 스레드(게임 스레드) 전용이다.
class ROCKS_WORLDINTEGRATION_API DynamicMaterialValues {
public:
    explicit DynamicMaterialValues(Allocator& allocator) noexcept : values_(allocator) {
    }

    // name의 값을 적는다(이름과 종류가 같은 값이 있으면 바꾼다). 값이 실제로 바뀌면 Version이 1
    // 오른다. 오류: None 이름 InvalidArgument, 할당 실패.
    Result<void> SetScalar(Name name, float value) noexcept;
    Result<void> SetVector(Name name, const LinearColor& value) noexcept;

    // 값이 바뀔 때마다 오른다(처음 0).
    uint64 Version() const noexcept {
        return version_;
    }

    Span<const DynamicMaterialValue> Values() const noexcept {
        return values_.View();
    }

private:
    Result<void> Store(const DynamicMaterialValue& entry) noexcept;

    Array<DynamicMaterialValue> values_;
    uint64 version_ = 0;
};

} // namespace rocks
