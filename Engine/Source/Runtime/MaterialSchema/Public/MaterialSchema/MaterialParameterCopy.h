#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialParameterInfo.h>

// 머티리얼 파라미터 표 복사다(Docs/Design/UiToolkit 41.12절 b4 1·2항 — 동적 인스턴스와 UI 렌더러가
// 함께 쓴다).
// - TryCopyMaterialParameters: 리플렉션 깊은 복사라 키의 호출 경로 배열까지 allocator로 새로
//   만든다(표를 처음 쥘 때).
// - MaterialParameterValue: 실행 중 바뀌는 칸(수 값·텍스처 번호)만이다. 같은 표의 값만 오갈 때 키를
//   복사하지 않는다(매 프레임 바꾸는 애니메이션도 할당이 없다).
//
// 사용 예:
//   auto copy = material::TryCopyMaterialParameters(material.parameters.View(), allocator);
//   if (!copy) { return Result<void>::Failure(copy.Error()); }
//   (void)material::CopyMaterialParameterValues(instance.Parameters(), pending.View());
//   (void)material::ApplyMaterialParameterValues(pending.View(), copy.Value().View());
namespace rocks::material {

// 파라미터 하나의 실행 값이다(MaterialParameterInfo의 defaults·texture와 같은 뜻).
struct MaterialParameterValue {
    double values[MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
    uint32 texture = NoMaterialReference;
};

// parameters를 allocator로 깊게 복사한다(같은 순서·길이). 오류: 할당 실패(넘침 포함).
ROCKS_MATERIALSCHEMA_API Result<Array<MaterialParameterInfo>>
TryCopyMaterialParameters(Span<const MaterialParameterInfo> parameters,
                          Allocator& allocator) noexcept;

// parameters의 값을 values에 옮긴다(번호마다). 길이가 다르면 InvalidArgument다(아무것도 바꾸지
// 않는다).
ROCKS_MATERIALSCHEMA_API Result<void>
CopyMaterialParameterValues(Span<const MaterialParameterInfo> parameters,
                            Span<MaterialParameterValue> values) noexcept;

// values를 parameters에 덮어쓴다(번호마다 defaults·texture만 — 키·이름·종류는 그대로). 길이가
// 다르면 InvalidArgument다(아무것도 바꾸지 않는다).
ROCKS_MATERIALSCHEMA_API Result<void>
ApplyMaterialParameterValues(Span<const MaterialParameterValue> values,
                             Span<MaterialParameterInfo> parameters) noexcept;

} // namespace rocks::material
