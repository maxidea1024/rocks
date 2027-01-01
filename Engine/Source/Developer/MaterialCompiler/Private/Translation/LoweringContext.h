#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialAttributeEntry.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialCollectionLayout.h>
#include <MaterialCompiler/MaterialColorCurveSnapshot.h>
#include <MaterialCompiler/MaterialFontFacts.h>
#include <MaterialCompiler/MaterialSourceProvider.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialCompiler/MaterialSparseVolumeTextureFacts.h>
#include <MaterialCompiler/MaterialVirtualTextureFacts.h>
#include <MaterialCompiler/MaterialTextureFacts.h>
#include <MaterialCompiler/MaterialTargetField.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialAttributeDefinition.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/NodeTypeDescriptor.h>

#include "AggregateLayout.h"
#include "DeferredModelCondition.h"
#include "FunctionOverrideHit.h"
#include "SurfaceBasisVector.h"
#include "SurfaceRecord.h"

// lowering 함수 하나가 보는 노드 문맥이다(Docs/Design/MaterialSystem 6.8절). 입력 값 요청(연결 →
// 핀 사용자 값 → 정의 기본값 → 필수 입력 오류), 속성 읽기, 출력 기록, 진단, 타입 규칙을 지키는 연산
// 도우미("입력 값과 변환"·"연산 묶음별 수 종류")를 준다.
//
// 값 규칙: 그래프 오류가 난 자리는 NoIrValue다. 도우미는 피연산자에 NoIrValue가 있으면 진단 없이
// NoIrValue를 돌려준다(오류가 한 번만 남는다).
namespace rocks::material::detail {

class Translator;

// 핀 타입이 정하는 IR 타입이다(수·Bool 타입만 — 텍스처·Numeric·Any는 false).
bool LoweringPinIrType(MaterialPinType pin, IrType& out) noexcept;

// 진단 문구용 타입 이름이다(HLSL 철자, 텍스처는 UE DescribeType 이름 — 영어).
StringView LoweringTypeName(IrType type) noexcept;

enum class EvaluationContext : uint8;

// 연산 묶음별 수 종류 규칙이다(6.8절 "연산 묶음별 수 종류").
enum class NumberRule : uint8 {
    // (a) Double 허용. 단항은 Int·UInt를 Float로 바꾼다.
    Arithmetic = 0,
    // Double은 Float로 낮추고 정수는 그대로다(Modulo·Clamp).
    NoDouble = 1,
    // (b) Float 전용: Double은 낮추고 Int·UInt는 Float로 바꾼다.
    FloatOnly = 2,
    // (c) 정수 전용: Float·Double은 V1이다.
    IntegerOnly = 3,
    // (d) Bool 전용.
    Logical = 4,
    // 같음 비교: Bool끼리도 받고, 그 밖은 Arithmetic과 같다.
    Equality = 5
};

class LoweringContext {
public:
    LoweringContext(Translator& translator, const nodegraph::GraphNode& node,
                    const MaterialNodeDefinition& definition) noexcept;

    LoweringContext(const LoweringContext&) = delete;
    LoweringContext& operator=(const LoweringContext&) = delete;

    const nodegraph::GraphNode& Node() const noexcept {
        return node_;
    }

    const MaterialNodeDefinition& Definition() const noexcept {
        return definition_;
    }

    IrBuilder& Builder() noexcept;
    // 번역 결과를 담는 allocator다.
    Allocator& GetAllocator() noexcept;

    // 번역 입력의 이름 pool이다(동적 핀 키 원문 등).
    NamePool& Names() noexcept;

    // 지금 번역 중인 평가 문맥이다(6.9절).
    EvaluationContext Context() const noexcept;

    // RVT 출력 노드 입력을 번역하는 중인가(6.11절 MS2d3 RVT 범위).
    bool InVirtualTextureScope() const noexcept;

    // 번역 중인 머티리얼의 기본 속성(영역·블렌드 모드)이다.
    const MaterialTraitsDesc& Traits() const noexcept;

    // 노멀 입력이 tangent 공간인가다(UE IsTangentSpaceNormal — DeferredDecal은 늘, HT:4353).
    bool TangentSpaceNormal() const noexcept;

    // 번역 대상이다. field를 읽은 항목으로 기록한다(6.9절 MS2b3 — 쿠킹 번역 키).
    const MaterialTranslationTarget& Target(MaterialTargetField field) noexcept;

    // 번역기가 스스로 넣는 표면 기저 값이다(표면 Normal·Tangent 칸 기본값, slab·고전 표면 기저
    // 입력의 기본값, 표면 export 기본 칸 — 6.9절 "표면 노멀 입력" 개정 149). 대상 lightBake면 UE
    // 내보내기 캔버스 기저(정점 노멀 (0, 0, 1)·정점 tangent (1, 0, 0) — Docs/Design/Ignis 14.9.1절
    // "표면 기저")이고, 아니면 문맥 값 VertexNormal·VertexTangent다. 사용자 노드는 이 함수를 쓰지
    // 않는다(문맥 값 그대로).
    Result<IrValueId> SurfaceVertexBasis(SurfaceBasisVector which) noexcept;

    // 연결된 표면 기저 입력(Float3)을 표면 기저 값으로 바꾼다. tangent 공간(TangentSpaceNormal)이면
    // TransformTangentNormalToWorld(정규화 포함), world 공간이면 정규화다(UE
    // TransformNormalFromRequestedBasisToWorld). 대상 lightBake면 결과가 늘 접선 공간이다: tangent
    // 공간은 정규화만(캔버스 기저는 단위 행렬), world 공간은 정규화 뒤
    // TransformWorldVectorToTangent. vector가 NoIrValue면 그대로 돌려준다.
    Result<IrValueId> SurfaceBasisFromInput(IrValueId vector) noexcept;

    // 표면 export가 NoV에 쓰는 시점 방향이다. 대상 lightBake면 상수 (0, 0, 1)(UE
    // FLightmassMaterialCompiler::CameraVector — 캔버스 값), 아니면 문맥 값 CameraVector다.
    Result<IrValueId> SurfaceViewVector() noexcept;

    // 번역 입력의 static 파라미터 값이다(6.10절 MS2c2, 12.10절 MS7a0 — id·종류가 같고, 레이어 안
    // 노드는 그 레이어 scope 값에만, 밖·공유 노드는 Global 값에만 맞는다). 없으면 null이다(노드
    // 기본값을 쓴다). 오류: 속성 읽기 실패.
    Result<const MaterialStaticParameterValue*>
    FindStaticParameter(Guid id, MaterialStaticParameterKind kind) noexcept;

    // 그래프에 노드가 없는 정적 스위치 id가 켜졌는지다(IsGeneratedStaticSwitch). 값이 없으면
    // 거짓이다. 레이어 안에서도 Global 값을 본다.
    bool GeneratedSwitch(Guid id) const noexcept;

    // 도달 판정 모드인가다(MaterialTranslationInput::allStaticBranches — 5.4절 V12 개정 65).
    bool AllStaticBranches() const noexcept;
    // 번역 입력의 칠 layer weight와 미리보기 여부다(지형 14.6.2절).
    Span<const MaterialStaticLayerWeight> LayerWeights() const noexcept;
    bool Preview() const noexcept;
    // 도달 판정 모드에서 고르지 않은 값 alternative를 고른 값 chosen에 묶는다(Translator
    // AddStaticAlternative — 타입과 무관하게 alternative 위쪽이 조건부로 닿는다).
    Result<void> KeepStaticAlternative(IrValueId chosen, IrValueId alternative) noexcept;
    // 입력 key에 이어진 원본 값이다(static 전용·타입 검사 없음 — 연결이 없으면 NoIrValue). 도달
    // 판정이 static 입력 위쪽을 따라가는 데 쓴다.
    Result<IrValueId> RawInput(StringView key) noexcept;
    Result<IrValueId> RawInput(Name key) noexcept;
    // 도달 판정 모드의 static 선택이다: chosen과 others의 원본 값을 모두 번역하고 chosen 값(없으면
    // 처음으로 값이 있는 others)을 고른 값으로 삼아 나머지를 묶는다(KeepStaticAlternative).
    Result<IrValueId> ChooseStaticInput(Name chosen, Span<const Name> others) noexcept;

    // 번역 입력의 컬렉션 layout이다. 없으면 nullptr이다.
    const MaterialCollectionLayout* FindCollection(Guid asset) const noexcept;

    // 표면 기록을 더하고 그 표면 값을 돌려준다(record.node는 이 노드로 채운다 — 6.11절 MS2d1).
    Result<IrValueId> MakeSurface(SurfaceRecord record) noexcept;
    // 표면 값의 기록이다(아니면 nullptr).
    const SurfaceRecord* SurfaceOf(IrValueId value) const noexcept;

    // 속성 집합 값을 만든다(6.12절 MS2e1 — entries는 설정된 칸, 번역기 기록 밖의 배열이어야 한다).
    Result<IrValueId> MakeAttributes(Span<const MaterialAttributeEntry> entries) noexcept;
    // 속성 집합 값의 칸을 out에 복사한다(속성 집합 값이 아니면 false).
    Result<bool> CopyAttributes(IrValueId value, Array<MaterialAttributeEntry>& out) const noexcept;
    // 속성 정의다(내장 → 등록 테이블, 없으면 nullptr).
    const MaterialAttributeDefinition* FindAttribute(Guid id) const noexcept;
    const MaterialAttributeDefinition* FindAttributeByName(StringView name) const noexcept;
    // 키가 key인 내장 속성이다(Aggregate 동적 핀 — 키 = 속성 이름, 없으면 nullptr).
    Result<const MaterialAttributeDefinition*> FindAttributeByKey(Name key) noexcept;
    // 설정되지 않은 칸의 기본값이다(UE CompileDefaultValue — 6.12절 MS2e1 기본값 규칙).
    // FrontMaterial은 NoIrValue(표면 변환이 정한다).
    Result<IrValueId> AttributeDefault(const MaterialAttributeDefinition& definition) noexcept;
    // 칸 값(없으면 기본값)이다.
    Result<IrValueId> AttributeValue(Span<const MaterialAttributeEntry> entries,
                                     const MaterialAttributeDefinition& definition) noexcept;
    // 칸에 넣을 값을 속성 형으로 맞춘다(5.3절 Coerce — UE ValidCast). 표면 칸은 표면 값만 받는다.
    Result<IrValueId> FitAttribute(IrValueId value, const MaterialAttributeDefinition& definition,
                                   StringView pin) noexcept;

    // 사용자 aggregate(6.12절 개정 88). asset의 배치 번호다(처음이면 snapshot에서 중첩까지 해석하고
    // 번역 의존 Aggregate로 기록한다). 해석하지 못하면 이 노드 위치에 진단하고
    // NoAggregateLayout이다. 오류: 할당 실패.
    Result<uint32> ResolveAggregate(Guid asset) noexcept;
    const AggregateLayout& AggregateLayoutAt(uint32 layout) const noexcept;
    const AggregateSlot& AggregateSlotAt(uint32 layout, uint32 index) const noexcept;
    // aggregate 값을 만든다(values는 칸마다 값, 번역기 기록 밖의 배열이어야 한다).
    Result<IrValueId> MakeAggregate(uint32 layout, Span<const IrValueId> values) noexcept;
    // aggregate 값의 배치와 칸 값이다(aggregate 값이 아니면 false).
    Result<bool> CopyAggregate(IrValueId value, uint32& layout,
                               Array<IrValueId>& out) const noexcept;
    // 배치의 기본값 기록이다(칸마다 AggregateSlotDefault).
    Result<IrValueId> AggregateDefault(uint32 layout) noexcept;
    // 칸 하나의 기본값이다(UE EmitAttributeDefaultValue).
    Result<IrValueId> AggregateSlotDefault(const AggregateSlot& slot) noexcept;
    // value를 칸 형으로 맞춘다(UE MIR Cast — 수 칸은 복제·0 채움·앞 성분·수 종류 변환, 다른 칸은
    // 같은 형만). 맞지 않으면 pin 위치에 TypeMismatch를 진단하고 NoIrValue다.
    Result<IrValueId> FitAggregateSlot(IrValueId value, const AggregateSlot& slot,
                                       StringView pin) noexcept;
    // 진단용 형 이름이다(aggregate 값이면 그 표시 이름).
    StringView ValueTypeName(IrValueId value) const noexcept;
    StringView SlotTypeName(const AggregateSlot& slot) const noexcept;

    // texcoord를 조작할 수 있는 노드다(UE SetPotentiallyManipulateTexCoords — 광원 함수 atlas 호환
    // 판정, Renderer 32.14.7절 RS9e4).
    void NoteTexCoordManipulation() noexcept;

    // value가 결과에 닿고 models가 맞을 때만 이 노드 위치에 낼 오류다(지연 진단 — UE처럼 쓰이는
    // 출력의 검사만 남긴다, 6.10절 MS2c4). message는 문자열 상수여야 한다(번역 끝까지 산다).
    Result<void> DeferError(IrValueId value, MaterialDiagnosticCode code, StringView message,
                            DeferredModelCondition models = {}) noexcept;

    // UserSceneTexture 이름을 번호로 바꾼다. 상한을 넘으면 UE 문구로 진단하고 false다(6.10절
    // MS2c4).
    Result<bool> UseUserSceneTexture(StringView name, uint32& index) noexcept;

    // 번역 입력의 텍스처 사실이다(6.10절 MS2c3). 없으면 nullptr이다.
    const MaterialTextureFacts* FindTexture(Guid asset) const noexcept;

    // 번역 입력의 sparse volume texture 사실이다(6.14절 6항). 없으면 nullptr이다.
    const MaterialSparseVolumeTextureFacts* FindSparseVolumeTexture(Guid asset) const noexcept;

    // 번역 입력의 런타임 가상 텍스처 사실이다(Docs/Design/VirtualTexture 7.6절). 없으면
    // nullptr이다.
    const MaterialVirtualTextureFacts* FindVirtualTexture(Guid asset) const noexcept;

    // 번역 입력의 글꼴 사실이다(6.15절 2항). 없으면 nullptr이다.
    const MaterialFontFacts* FindFont(Guid asset) const noexcept;

    // 번역 입력의 원본 공급이다(없으면 nullptr).
    const MaterialSourceProvider* Sources() const noexcept;

    // 원본 공급의 색 커브 snapshot이다(6.13절 MS2f4 — 찾으면 번역 의존 ColorCurve로 기록한다).
    // 없거나 공급이 없으면 nullptr이다. 오류: 할당 실패.
    Result<const MaterialColorCurveSnapshot*> FindColorCurve(Guid asset) noexcept;

    // 원본 공급의 색 커브 atlas snapshot이다(6.10절 MS2c5 — 찾으면 번역 의존 CurveAtlas로
    // 기록한다). 없거나 공급이 없으면 nullptr이다. 오류: 할당 실패.
    Result<const MaterialCurveAtlasSnapshot*> FindCurveAtlas(Guid asset) noexcept;

    // 자기 샘플러를 쓰는 텍스처 slot(출처, id)을 센다. samplers는 그 slot의 샘플러 수다(SVT slot은
    // 둘). 번역 대상 maxSamplers를 넘으면 이 노드 위치에 V9를 진단하고 false다(6.10절 MS2c3).
    Result<bool> UseSampler(IrTextureSource source, Guid id, uint32 samplers = 1) noexcept;

    // 컬렉션 하나를 참조한다(6.10절 MS2c2). 머티리얼당 상한(MaxMaterialCollections)을 넘으면 이
    // 노드 위치에 V9를 진단하고 false다.
    Result<bool> UseCollection(Guid asset) noexcept;

    // 문맥 값 테이블(19.3.2절)의 name 값이다(IR Extern — 6.9절). 이전 정점 문맥에서 이전 변형이
    // 있는 값은 이전 프레임 값이다. arguments는 함수형 값의 인자(테이블의 argumentCount개)이고,
    // 하나라도 NoIrValue면 진단 없이 NoIrValue다. 오류: 테이블에 없는 이름이나 인자 수 불일치는
    // lowering 함수의 잘못이라 InvalidArgument.
    Result<IrValueId> ContextValue(StringView name, Span<const IrValueId> arguments = {}) noexcept;

    // 연결된 입력이 값 없이(오류가 이미 난 위쪽 노드) 들어왔는가. 그러면 이 노드는 실패로 끝나고,
    // 받는 쪽은 "값 없음"을 다시 진단하지 않는다(오류가 한 번만 남는다).
    bool Poisoned() const noexcept {
        return poisoned_;
    }

    // 속성 reader다. 정의에 속성이 없거나 Record를 읽지 못하면(InvalidProperty 진단) nullptr이다.
    Result<nodegraph::NodePropertyReader*> Properties() noexcept;

    // 속성 한 칸을 읽는다. 읽지 못하면 InvalidProperty를 진단하고 false다(out은 fallback).
    Result<bool> ReadFloat(StringView field, float fallback, float& out) noexcept;
    Result<bool> ReadDouble(StringView field, double fallback, double& out) noexcept;
    Result<bool> ReadInteger(StringView field, int64 fallback, int64& out) noexcept;
    Result<bool> ReadBool(StringView field, bool fallback, bool& out) noexcept;
    // field가 "parameterId"이고 노드 속성에 shared가 있으면(파라미터 노드) IR 정체 Guid로
    // 바꾼다(6.12절 MS2e2 파라미터 scope — 주 그래프 노드는 그대로).
    Result<bool> ReadGuid(StringView field, Guid& out) noexcept;
    // 파라미터 노드의 값 hook 결과다(12.8절 MS3d1 — 정의의 ParameterValue). 읽지 못하면
    // InvalidProperty를 진단하고 false다. 오류: hook이 없는 노드 InvalidArgument(lowering의 잘못),
    // 할당 실패.
    Result<bool> ParameterMetadata(MaterialParameterMetadata& out) noexcept;
    // 이 노드의 shared 속성이다(속성이 없거나 shared 필드가 없는 노드는 공유와 같다 — 정체와
    // 출처가 일대일). 오류: 속성 읽기·할당 실패.
    Result<bool> SharedParameter() noexcept;

    // 이 파라미터 노드(원래 parameterId)의 함수 인스턴스 override다(12.9절 MS6c 2항 — 없으면 null,
    // parameterId가 없는 노드도 null). 찾은 결과는 이어지는 RecordParameterOrigin이 출처에 남긴다.
    // 오류: 속성 읽기·할당 실패.
    Result<const MaterialFunctionParameterOverride*>
    FunctionOverride(MaterialParameterType type) noexcept;

    // 노드 속성의 원래 parameterId다(ReadGuid("parameterId")와 달리 함수 사본의 정체로 바꾸지
    // 않는다 — static 값·함수 인스턴스 override의 키). 읽었으면 true다(읽지 못하면 InvalidProperty
    // 진단).
    Result<bool> ReadRawParameterId(Guid& out) noexcept;

    // 이 노드가 MaterialSample로 펼친 샘플 머티리얼(이나 그 안 함수)의 사본인가(머티리얼 인스턴스
    // static 값은 샘플 안에 걸지 않는다 — 12.9절 MS6c 10항).
    bool SampledCopy() const noexcept;

    // 이 파라미터 노드의 출처를 기록한다(identity는 ReadGuid("parameterId")가 준 정체 — 공유
    // 여부는 속성 shared, 마지막 FunctionOverride 결과가 같은 parameterId면 그 override). 오류:
    // 할당 실패.
    Result<void> RecordParameterOrigin(Guid identity,
                                       const MaterialParameterMetadata& metadata) noexcept;
    // LinearColor 칸(r·g·b·a)이다.
    Result<bool> ReadColor(StringView field, float (&out)[MaxIrComponents]) noexcept;
    // MaterialAssetReference 칸의 AssetId Guid다(null이면 0).
    Result<bool> ReadAssetReference(StringView field, Guid& out) noexcept;

    // 동적 핀(정의의 동적 핀 함수 결과)이다. 함수가 없으면 비어 있다. 계산이 실패하면
    // InvalidProperty를 진단하고 비어 있다.
    Result<Span<const nodegraph::PinDescriptor>> DynamicPins() noexcept;

    // 정적 입력 key에 실제 연결이 있는가(비활성 노드는 통과 쌍을 따라간다 — 끊기면 연결 없음).
    Result<bool> IsConnected(StringView key) noexcept;

    // 정적·동적 입력 key에 실제 연결이 있는가.
    bool HasConnection(Name key) const noexcept;
    // 입력 key에 이어진 출력이 속성 집합인가다(번역하지 않는다 — Translator::InputIsAttributes).
    Result<bool> InputIsAttributes(Name key) const noexcept;

    // 정적 입력 key의 값이다: 연결 → 핀 사용자 값 → 정의 기본값(Float 상수). 셋 다 없으면 필수
    // 입력은 MissingInput을 진단하고, 아니면 진단 없이 NoIrValue다(IsConnected로 구분한다).
    Result<IrValueId> Input(StringView key) noexcept;

    // 동적 입력 key의 값이다. 연결이 없으면 fallback(있으면 Float 스칼라 상수)이고, 없고 required면
    // MissingInput이다.
    Result<IrValueId> DynamicInput(Name key, Optional<float> fallback, bool required) noexcept;
    // 정적 입력 key를 context 문맥에서 번역한 값이다(VertexInterpolator — 6.9절 MS2b4a). 연결이
    // 없으면 NoIrValue다.
    Result<IrValueId> InputInContext(EvaluationContext context, StringView key) noexcept;

    // 키 원문으로 찾는 동적 입력이다(필수 아님 — 연결이 없으면 fallback).
    Result<IrValueId> NamedDynamicInput(StringView key, Optional<float> fallback) noexcept;

    // 출력 하나를 기록한다. NoIrValue는 기록하지 않는다(받는 쪽이 NoIrValue를 본다).
    Result<void> Output(StringView key, IrValueId value) noexcept;
    Result<void> OutputByName(Name key, IrValueId value) noexcept;

    // 이 노드 위치의 진단이다. pin은 정적 키 원문(빈 문자열이면 노드 전체)이다.
    Result<void> Error(MaterialDiagnosticCode code, StringView pin, StringView message) noexcept;
    Result<void> Warning(MaterialDiagnosticCode code, StringView pin, StringView message) noexcept;
    Result<void> Info(MaterialDiagnosticCode code, StringView pin, StringView message) noexcept;

    // 이름으로 가리킨 핀(동적 핀 — None이면 노드 전체)의 진단이다.
    Result<void> ReportAt(nodegraph::GraphDiagnosticSeverity severity, MaterialDiagnosticCode code,
                          Name pin, StringView message) noexcept;

    // 잇지 않은 필수 입력의 오류다. 글에 핀의 표시 이름을 적는다("Missing input Alpha" — 이름이
    // 없는 핀은 "Missing input").
    Result<void> MissingInput(StringView pin) noexcept;

    // 이 노드가 펼친 FunctionInput 사본이면 그 호출 노드 입력(call, pin)이다(6.12절 MS2e2).
    bool FunctionInputBinding(Guid& call, Name& pin) const noexcept;
    // 호출 노드 call의 입력 pin 값이다(FunctionInput 사본 — 연결된 입력이 값 없이 오면 이 노드도
    // 실패다).
    Result<IrValueId> CallerInput(Guid call, Name pin, bool& connected) noexcept;
    // 이 레이어 노드의 결과다(6.12절 MS2e3). 활성 레이어가 없으면 passThrough가 참이고
    // NoIrValue다. 오류는 진단한 뒤 NoIrValue다.
    Result<IrValueId> LayerValue(bool& passThrough) noexcept;

    // 다른 노드(종류 expectedType)의 출력이다(NamedRerouteUsage의 선언 — 순환은 V2). 그 id의 노드가
    // 없거나 종류가 다르면 found가 거짓이다.
    Result<IrValueId> NodeOutput(Guid node, StringView expectedType, StringView pin,
                                 bool& found) noexcept;

    IrType TypeOf(IrValueId value) const noexcept;

    // 상수다. 유한하지 않으면 V11을 pin 위치에 진단하고 NoIrValue다.
    Result<IrValueId> FloatConstant(Span<const float> components, StringView pin) noexcept;
    Result<IrValueId> FloatScalar(float value) noexcept;
    Result<IrValueId> DoubleConstant(double value, StringView pin) noexcept;
    // type의 모든 성분이 0·1인 상수다(Bool은 false·true).
    Result<IrValueId> Zero(IrType type) noexcept;
    Result<IrValueId> One(IrType type) noexcept;

    // 수 종류를 바꾼다(같으면 그대로).
    Result<IrValueId> Convert(IrValueId value, IrScalar scalar) noexcept;
    // 스칼라를 components개로 복제한다(이미 그 폭이면 그대로).
    Result<IrValueId> Splat(IrValueId value, uint8 components) noexcept;
    // 앞 components 성분이다(같은 폭이면 그대로).
    Result<IrValueId> Prefix(IrValueId value, uint8 components) noexcept;
    Result<IrValueId> Swizzle(IrValueId value, Span<const uint8> components) noexcept;
    Result<IrValueId> Append(IrValueId left, IrValueId right) noexcept;

    // 규칙대로 피연산자를 맞춘 연산이다(폭: 같거나 한쪽 스칼라, 수 종류: rule). 규칙을 어기면
    // V1이다.
    Result<IrValueId> Unary(IrOp op, IrValueId value, NumberRule rule) noexcept;
    Result<IrValueId> Binary(IrOp op, IrValueId left, IrValueId right, NumberRule rule) noexcept;
    Result<IrValueId> Ternary(IrOp op, IrValueId first, IrValueId second, IrValueId third,
                              NumberRule rule) noexcept;

    // 조건 선택이다. 두 값은 산술 공통 타입(Bool끼리도 된다)이고 조건은 Bool 스칼라나 같은 폭이다.
    Result<IrValueId> Select(IrValueId condition, IrValueId whenTrue, IrValueId whenFalse) noexcept;
    // 동적 분기다(조건 Bool 스칼라).
    Result<IrValueId> Branch(IrValueId condition, IrValueId whenTrue, IrValueId whenFalse) noexcept;

    // 출력 노드 핀처럼 타입이 정해진 자리로의 암묵 변환이다(5.3절). pin은 진단 위치다.
    Result<IrValueId> Coerce(IrValueId value, MaterialPinType type, StringView pin) noexcept;

    // Float width 핀 자리로의 암묵 변환이다(Coerce — 스칼라 복제, 넓은 벡터는 앞 성분, 좁은 벡터는
    // V1). UE Substrate·custom 출력 입력처럼 HLSL 암묵 변환을 따르는 자리에 쓴다(6.11절).
    Result<IrValueId> CoerceToWidth(IrValueId value, uint8 width, StringView pin) noexcept;

    // values의 산술 공통 타입이다(폭: 같거나 스칼라, 수 종류: 6.8절). 맞지 않으면 V1을 진단하고
    // 빈 Optional이다. Bool은 모두 Bool일 때만 받는다.
    Result<Optional<IrType>> CommonType(Span<const IrValueId> values, NumberRule rule) noexcept;

    // value를 type으로 맞춘다(스칼라 복제 + 수 종류 변환 — CommonType 결과용).
    Result<IrValueId> Cast(IrValueId value, IrType type) noexcept;

    // UE CoerceParameter와 같은 맞춤이다(6.8절 "첫 인자 타입"): 수 종류를 target으로 바꾸고, 폭은
    // 같으면 그대로, 스칼라는 복제, target이 스칼라면 첫 성분이다. 그 밖(다른 폭의 두 벡터)과
    // Bool·수 섞임은 V1을 pin 위치에 진단하고 NoIrValue다.
    Result<IrValueId> CoerceTo(IrValueId value, IrType target, StringView pin) noexcept;

    // 값이 Float 스칼라 상수면 그 값이다.
    bool ConstantFloat(IrValueId value, float& out) const noexcept;
    // 값이 Bool 스칼라 상수면 그 값이다.
    bool ConstantBool(IrValueId value, bool& out) const noexcept;
    // 값이 성분 expected(폭 = 성분 수)인 Float 상수인가다.
    bool IsFloatConstant(IrValueId value, Span<const float> expected) const noexcept;

private:
    Result<Name> PinName(StringView key) noexcept;
    const MaterialPinDefinition* FindPin(StringView key) const noexcept;
    Result<IrValueId> PinValue(const MaterialPinDefinition& pin, Name name) noexcept;
    Result<IrValueId> Connected(Name name, bool& connected) noexcept;
    Result<void> Diagnose(nodegraph::GraphDiagnosticSeverity severity, MaterialDiagnosticCode code,
                          StringView pin, StringView message) noexcept;
    Result<void> TypeError(StringView message, IrType left, IrType right) noexcept;
    // 속성 집합 둘의 칸별 선택이다(Select·Branch — 6.12절 MS2e1).
    Result<IrValueId> SelectAttributes(IrValueId condition, IrValueId whenTrue, IrValueId whenFalse,
                                       bool branch) noexcept;
    // aggregate 둘의 칸별 선택이다(Select·Branch — 6.12절 개정 88).
    Result<IrValueId> SelectAggregates(IrValueId condition, IrValueId whenTrue, IrValueId whenFalse,
                                       bool branch) noexcept;
    Result<uint32> ResolveAggregateAt(Guid asset, Array<Guid>& path) noexcept;
    // UE MIR CastToPrimitive다(수 값 → 수 형).
    Result<IrValueId> ConstructCast(IrValueId value, IrType type) noexcept;
    // 텍스처 값이면 V1을 진단하고 rejected를 참으로 한다(돌려주는 값은 NoIrValue). 아니면 value다.
    Result<IrValueId> RejectTexture(IrValueId value, bool& rejected) noexcept;

    Translator& translator_;
    const nodegraph::GraphNode& node_;
    const MaterialNodeDefinition& definition_;
    SystemAllocator scratch_;
    Optional<nodegraph::NodePropertyReader> properties_;
    bool propertiesOpened_ = false;
    nodegraph::PinList dynamicPins_;
    bool dynamicPinsComputed_ = false;
    // 마지막 FunctionOverride 결과다(출처 기록용).
    FunctionOverrideHit functionOverride_{};
    bool poisoned_ = false;
    // RejectTexture의 마지막 판정이다(도우미 안에서만 쓴다).
    bool textureRefused_ = false;
};

} // namespace rocks::material::detail
