#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeScriptInputItem.h>
#include <Plume/PlumeScriptInputSources.h>

namespace rocks {

struct PlumeCompiledScriptData;
struct PlumeCompiledSystemData;
class PlumeParameterStore;

// 스크립트 하나의 uniform slot과 매개변수 열을 채우는 계획이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.5절). 묶음 초기화 때 스크립트마다 한 번 만들고 프레임마다
// 계획을 따라 값을 옮긴다(이름 비교 없음).
//
// 근원별 값: InstanceAttribute는 인스턴스 데이터셋 행의 성분, Engine은 PlumeEngineValueBits,
// User는 저장소 값 byte를 타입 layout offset으로(half는 float32로 넓힘), LiveConstant는 결과 형식
// 값 byte(FillConstants — 한 번), Unbound는 0이다. 성분 차례는 float → int32 → half다(컴파일러
// 성분 차례와 같다).
//
// 사용 예:
//   auto plan = PlumeScriptInputPlan::Build(data.emitters[0].particleUpdate, data, 0);
//   plan.Value().FillConstants(uniforms);                   // 한 번
//   plan.Value().FillUniforms(uniforms, sources);           // 프레임마다
//   plan.Value().RefillRunUniforms(uniforms, frame);        // 생성 실행마다
//
// 오류(Build): 근원 번호·slot 범위·즉시 상수 크기·인스턴스 속성 크기·매개변수 근원 종류가 결과
// 형식과 어긋나면 CorruptData, 엔진 상수 이름에 공급 종류가 없으면 Unsupported, User·매개변수
// 타입 layout이 slot 수와 다르면 TypeMismatch다.
// 수명: script는 가리키지 않는다(필요한 값을 복사한다). data(즉시 상수·인스턴스 layout·User 이름)는
// 가리키므로 계획보다 오래 살아야 한다(설정의 compiled와 같은 수명 규칙).
class ROCKS_PLUME_API PlumeScriptInputPlan {
public:
    PlumeScriptInputPlan(PlumeScriptInputPlan&&) noexcept = default;
    PlumeScriptInputPlan& operator=(PlumeScriptInputPlan&&) noexcept = default;
    PlumeScriptInputPlan(const PlumeScriptInputPlan&) = delete;
    PlumeScriptInputPlan& operator=(const PlumeScriptInputPlan&) = delete;

    // scriptEmitter는 입자 스크립트의 이미터 번호, 시스템 스크립트면 −1이다(엔진 값 문맥).
    static Result<PlumeScriptInputPlan> Build(const PlumeCompiledScriptData& script,
                                              const PlumeCompiledSystemData& data,
                                              int32 scriptEmitter) noexcept;

    // LiveConstant uniform을 쓴다(초기화 때 한 번). uniforms 크기는 UniformCount() 이상이다.
    void FillConstants(Span<uint32> uniforms) const noexcept;

    // LiveConstant 밖의 모든 uniform을 sources로 쓴다(갱신 전 한 번).
    void FillUniforms(Span<uint32> uniforms, const PlumeScriptInputSources& sources) const noexcept;

    // 실행마다 바뀌는 엔진 값(Engine.ExecutionCount·Engine.Emitter.TotalSpawnedParticles·
    // Emitter.SpawnGroup)만 다시 쓴다.
    void RefillRunUniforms(Span<uint32> uniforms, const PlumeEngineFrame& frame) const noexcept;

    // 매개변수 열의 row행을 sources로 쓴다(시스템 단계 — 행 = 인스턴스). 열은 parameterLayout의
    // float·int32 열이고(수가 모자라면 Fatal) 각 열은 row보다 많은 행을 가져야 한다(호출자가
    // 인스턴스 수만큼 잡는다 — 검사하지 않는다).
    void FillParameterRow(Span<float* const> floatColumns, Span<int32* const> int32Columns,
                          usize row, const PlumeScriptInputSources& sources) const noexcept;

    // 스크립트 uniform slot 수(결과 형식 stats.uniformCount)다. 채우기 span은 이 크기 이상이다.
    uint32 UniformCount() const noexcept;

    // 계획 원소다(uniform은 결과 형식 차례, 매개변수는 parameterLayout 차례). span은 계획이 살아
    // 있는 동안 유효하다.
    Span<const PlumeScriptInputItem> Uniforms() const noexcept;
    Span<const PlumeScriptInputItem> Parameters() const noexcept;

private:
    PlumeScriptInputPlan() noexcept;

    Array<PlumeScriptInputItem> uniforms_;
    Array<PlumeScriptInputItem> parameters_;
    Array<uint32> runUniforms_;                    // uniforms_ 안 번호
    Array<PlumeDataSetVariable> parameterColumns_; // parameters_ 차례, name은 비움
    const PlumeCompiledSystemData* data_ = nullptr;
    uint32 uniformCount_ = 0;
    bool systemStage_ = false;
};

// userNames 원소마다 저장소 번호를 찾아 out에 쓴다(없으면 −1). out 크기는 data.userNames 수와
// 같아야 한다(다르면 Fatal). 인스턴스가 저장소를 만든 뒤와 매개변수를 더하거나 뺀 뒤 부른다.
//
// 사용 예:
//   Array<int32> indices(allocator); // 크기 data.userNames.Size()
//   PlumeResolveUserIndices(data, instanceUsers, indices.View());
ROCKS_PLUME_API void PlumeResolveUserIndices(const PlumeCompiledSystemData& data,
                                             const PlumeParameterStore& users,
                                             Span<int32> out) noexcept;

} // namespace rocks
