#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialAttributeEntry.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialAttributeDefinition.h>
#include <MaterialSchema/MaterialPinType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::material {

namespace detail {

class LoweringContext;
class Translator;

} // namespace detail

// 모듈이 등록한 노드의 lowering 함수가 보는 문맥이다(Docs/Design/Terrain 14.6.1절). 노드의 속성과
// 입력 값을 읽고, 값을 계산하고, 출력 핀에 값을 낸다. 번역기만 만든다.
//
// 값: 모든 값은 IR 값 번호(IrValueId)다. 그래프 오류가 난 자리는 NoIrValue이고, 피연산자에
// NoIrValue가 있는 계산은 진단 없이 NoIrValue를 돌려준다. 그래서 오류 하나가 한 번만 진단된다.
// 함수는 계산마다 NoIrValue를 확인하지 않아도 된다.
//
// 오류: Result 실패는 할당 실패 같은 시스템 오류뿐이고 그대로 돌려준다. 그래프의 잘못(타입이 맞지
// 않음 등)은 이 노드 위치에 진단하고 NoIrValue로 성공한다. 정의에 없는 정적 핀 키를 물으면
// InvalidArgument다(lowering 함수의 잘못).
//
// 핀: 정적 핀은 정의의 키(StringView)로, 동적 핀은 DynamicPins가 준 이름(Name)으로 가리킨다.
//
// 사용 예(B를 weight만큼 섞는 노드):
//   auto a = context.Input("A");
//   auto b = context.Input("B");
//   float weight = 0.0f;
//   auto read = context.ReadFloat("weight", 0.0f, weight);
//   if (!a || !b || !read) { ... 실패를 돌려준다 ... }
//   if (!read.Value()) { return Result<void>::Success(); } // 진단했다
//   auto alpha = context.FloatScalar(weight);
//   auto mixed = context.Lerp(a.Value(), b.Value(), alpha.Value());
//   return context.Output("Result", mixed.Value());
//
// 스레드: 번역 하나 안에서만 쓴다. 수명: 함수가 돌아가면 쓰지 않는다.
class ROCKS_MATERIALCOMPILER_API MaterialLoweringContext {
public:
    MaterialLoweringContext(const MaterialLoweringContext&) = delete;
    MaterialLoweringContext& operator=(const MaterialLoweringContext&) = delete;

    // 속성. 읽지 못하면 InvalidProperty를 진단하고 거짓이다(out은 fallback이나 0).
    //
    // 노드 속성 reader다. 아래 함수로 읽지 못하는 모양(struct 배열 등)에 쓴다. 정의에 속성이 없거나
    // 읽지 못하면(진단했다) nullptr이다.
    Result<nodegraph::NodePropertyReader*> Properties() noexcept;
    Result<bool> ReadFloat(StringView field, float fallback, float& out) noexcept;
    // 정수와 열거 필드다.
    Result<bool> ReadInteger(StringView field, int64 fallback, int64& out) noexcept;
    Result<bool> ReadBool(StringView field, bool fallback, bool& out) noexcept;
    Result<bool> ReadColor(StringView field, float (&out)[MaxIrComponents]) noexcept;
    Result<bool> ReadGuid(StringView field, Guid& out) noexcept;
    // MaterialAssetReference 필드의 에셋이다(비었으면 0).
    Result<bool> ReadAssetReference(StringView field, Guid& out) noexcept;

    // 정적 입력 pin의 값이다: 연결 → 핀의 사용자 값 → 정의 기본값. 셋 다 없으면 필수 입력은
    // MissingInput을 진단하고, 아니면 진단 없이 NoIrValue다.
    Result<IrValueId> Input(StringView pin) noexcept;
    Result<bool> IsConnected(StringView pin) noexcept;
    // 입력에 속성 집합이 이어졌는가다. 입력을 번역하지 않고 이어진 출력 핀의 타입만 본다. 연결이
    // 없으면 거짓이다.
    Result<bool> InputIsAttributes(StringView pin) noexcept;

    // 노드의 동적 핀이다(정의의 dynamicPins 결과). 계산하지 못하면 InvalidProperty를 진단하고
    // 비어 있다.
    Result<Span<const nodegraph::PinDescriptor>> DynamicPins() noexcept;
    // 동적 입력 pin의 값이다. 연결이 없으면 fallback의 스칼라 상수이고, fallback도 없으면
    // NoIrValue다(required면 MissingInput을 진단한다).
    Result<IrValueId> DynamicInput(Name pin, Optional<float> fallback = {},
                                   bool required = false) noexcept;
    Result<bool> DynamicInputConnected(Name pin) noexcept;
    Result<bool> DynamicInputIsAttributes(Name pin) noexcept;

    // 번역 때 정한 입력 하나를 고른다. 고른 쪽만 번역한다(늦은 입력 노드에서 쓴다 —
    // MaterialLoweringEntry::lazyInputs). 고르지 않은 입력도 다른 static 값에서는 쓰일 수 있으므로
    // others로 함께 알린다: 에디터의 도달 판정(FindReachingUnknownNodes)이 그 위쪽까지 닿는 것으로
    // 본다. 판정 중에는 chosen이 비었으면 이어진 others의 값을 대신 돌려줄 수 있다.
    Result<IrValueId> ChooseInput(StringView chosen, Span<const StringView> others) noexcept;
    Result<IrValueId> ChooseInput(Name chosen, Span<const Name> others) noexcept;

    // 출력 핀 하나의 값이다. NoIrValue는 기록하지 않는다. 같은 핀에 두 번 내면 InvalidArgument다.
    Result<void> Output(StringView pin, IrValueId value) noexcept;
    Result<void> OutputByName(Name pin, IrValueId value) noexcept;

    // 이 노드 위치의 진단이다. pin이 비었으면 노드 전체다. Error가 하나라도 있으면 번역은 실패다.
    Result<void> Error(MaterialDiagnosticCode code, StringView pin, StringView message) noexcept;
    Result<void> Error(MaterialDiagnosticCode code, Name pin, StringView message) noexcept;
    Result<void> Warning(MaterialDiagnosticCode code, StringView pin, StringView message) noexcept;
    Result<void> Warning(MaterialDiagnosticCode code, Name pin, StringView message) noexcept;

    // 성분 1–4개의 상수다. 유한하지 않으면 NonFiniteConstant를 진단한다.
    Result<IrValueId> FloatConstant(Span<const float> components) noexcept;
    Result<IrValueId> FloatScalar(float value) noexcept;
    // 모든 성분이 0인 type 상수다.
    Result<IrValueId> Zero(IrType type) noexcept;
    // value의 타입이다. value는 NoIrValue가 아니어야 한다.
    IrType TypeOf(IrValueId value) const noexcept;
    // 수 종류를 바꾼다.
    Result<IrValueId> Convert(IrValueId value, IrScalar scalar) noexcept;
    // 스칼라를 성분 components개로 복제한다.
    Result<IrValueId> Splat(IrValueId value, uint8 components) noexcept;
    // 성분 번호(0–3) 순서대로 뽑는다.
    Result<IrValueId> Swizzle(IrValueId value, Span<const uint8> components) noexcept;
    // 두 값의 성분을 잇는다(합 4까지 — Append 노드).
    Result<IrValueId> Append(IrValueId left, IrValueId right) noexcept;
    // 핀 타입 자리로의 암묵 변환이다. 맞지 않으면 pin 위치에 TypeMismatch를 진단한다.
    Result<IrValueId> Coerce(IrValueId value, MaterialPinType type, StringView pin) noexcept;
    Result<IrValueId> Coerce(IrValueId value, MaterialPinType type, Name pin) noexcept;

    // 같은 이름의 엔진 노드와 같은 계산이다: 폭은 같거나 한쪽이 스칼라이고, 받는 수 종류도 그
    // 노드의 규칙이다(Lerp·Dot은 float로 계산하고 Clamp는 double을 float로 낮춘다).
    Result<IrValueId> Add(IrValueId left, IrValueId right) noexcept;
    Result<IrValueId> Subtract(IrValueId left, IrValueId right) noexcept;
    Result<IrValueId> Multiply(IrValueId left, IrValueId right) noexcept;
    Result<IrValueId> Divide(IrValueId left, IrValueId right) noexcept;
    Result<IrValueId> Min(IrValueId left, IrValueId right) noexcept;
    Result<IrValueId> Max(IrValueId left, IrValueId right) noexcept;
    Result<IrValueId> Dot(IrValueId left, IrValueId right) noexcept;
    Result<IrValueId> Clamp(IrValueId value, IrValueId low, IrValueId high) noexcept;
    Result<IrValueId> Lerp(IrValueId a, IrValueId b, IrValueId alpha) noexcept;
    // condition이 참이면 whenTrue, 아니면 whenFalse다. condition은 Bool 스칼라나 같은 폭의
    // Bool이다.
    Result<IrValueId> Select(IrValueId condition, IrValueId whenTrue, IrValueId whenFalse) noexcept;

    // 텍스처 좌표 채널 index(0–7)의 UV다(TextureCoordinate 노드). 범위 밖이면 InvalidProperty를
    // 진단한다.
    Result<IrValueId> TextureCoordinate(int64 index) noexcept;

    // 지형 weightmap을 읽는 텍스처 좌표(Float2)다. 보통은 텍스처 좌표 채널 3이다. 정적 스위치
    // WeightmapUvScaleBiasParameterName을 켠 instance면 그 파라미터의 scale을 곱하고 bias를 더한다
    // (Polyte 지형 — Docs/Design/Terrain 16.5절). StaticLayerWeight도 이 좌표로 읽는다.
    Result<IrValueId> WeightmapTextureCoordinate() noexcept;

    // 칠 layer의 weight(Float 스칼라)를 out에 담는다. 칠한 weight는 지형 컴포넌트의 weightmap에서
    // 읽는다(MaterialInstance::staticLayerWeights가 layer마다 몇 번 weightmap인지를 준다).
    //
    // 거짓이면 이 변형에 그 layer가 없다. 노드는 weight 0으로 계산하는 대신 그 layer의 입력을 아예
    // 번역하지 않아야 쓰지 않는 텍스처가 셰이더에 남지 않는다(늦은 입력). 진단한 오류는 참이고
    // out은 NoIrValue다. 미리보기에서는 previewWeight가 없는 layer의 weight를 대신한다(비었으면
    // 거짓). layerName은 대소문자를 구분하지 않고, 비면 InvalidProperty를 진단한다.
    //
    // 사용 예:
    //   IrValueId weight = NoIrValue;
    //   auto found = context.StaticLayerWeight(layer, previewWeight, weight);
    //   if (!found) { return Result<void>::Failure(found.Error()); }
    //   if (!found.Value()) { return context.Output("Result", base); } // layer가 없다
    Result<bool> StaticLayerWeight(StringView layerName, Optional<float> previewWeight,
                                   IrValueId& out) noexcept;

    // Material Attributes. 속성 정의다(엔진 속성과 등록한 custom 속성, 없으면 nullptr).
    const MaterialAttributeDefinition* FindAttribute(Guid id) const noexcept;
    // 이미 번역한 value가 속성 집합인가다(NoIrValue는 거짓).
    bool IsAttributes(IrValueId value) const noexcept;
    // 속성 집합 값을 만든다. entries는 설정된 칸이다(값은 FitAttribute로 맞춘 것).
    Result<IrValueId> MakeAttributes(Span<const MaterialAttributeEntry> entries) noexcept;
    // 속성 집합 값의 설정된 칸을 out에 담는다(out의 이전 내용은 지운다). 속성 집합이 아니면
    // 거짓이다.
    Result<bool> ReadAttributes(IrValueId value, Array<MaterialAttributeEntry>& out) noexcept;
    // entries에 있는 칸의 값이고, 없으면 속성의 기본값이다.
    Result<IrValueId> AttributeValue(Span<const MaterialAttributeEntry> entries,
                                     const MaterialAttributeDefinition& definition) noexcept;
    // 설정되지 않은 칸의 기본값이다. Surface 타입 속성은 기본값이 없어 NoIrValue다.
    Result<IrValueId> AttributeDefault(const MaterialAttributeDefinition& definition) noexcept;
    // value를 속성의 타입으로 맞춘다. 맞지 않으면 TypeMismatch를 진단한다.
    Result<IrValueId> FitAttribute(IrValueId value, const MaterialAttributeDefinition& definition,
                                   StringView pin) noexcept;
    Result<IrValueId> FitAttribute(IrValueId value, const MaterialAttributeDefinition& definition,
                                   Name pin) noexcept;

    // shading model은 더해 섞을 수 없으므로 고른다: weight ≥ 0.5면 layer, 아니면 base다.
    Result<IrValueId> BlendShadingModel(IrValueId base, IrValueId layer, IrValueId weight) noexcept;

private:
    friend class detail::Translator;

    explicit MaterialLoweringContext(detail::LoweringContext& context) noexcept
        : context_(context) {
    }

    detail::LoweringContext& context_;
};

} // namespace rocks::material
