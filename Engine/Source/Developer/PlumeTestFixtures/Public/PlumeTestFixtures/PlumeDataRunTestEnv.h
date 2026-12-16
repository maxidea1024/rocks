#pragma once

#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Platform/Memory.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeUniformSourceKind.h>

// 읽은 결과 형식(PlumeCompiledSystemData — ReadPlumeCompiledSystemData)을 PlumeVm으로 돌리는 시험
// 도움이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md golden 틀 4 —
// PU5 시뮬레이션과 같은 입력). uniform은 근원 표로만 채운다: 인스턴스 속성은 시스템 갱신 실행의
// 출력 열, 즉시 상수는 형식 값, 엔진·User 값은 시험이 정한 값 함수.
//
// 사용 예:
//   DataRun spawn(data.emitters[0].particleSpawn, data.emitters[0].particleLayout, rows);
//   DataRunFill(spawn, data, &systemUpdate, values);
//   spawn.Execute();
namespace rocks::plume_compiler_test {

// 인스턴스 속성 근원을 읽는 행이다(시스템 인스턴스 하나).
inline constexpr usize DataRunInstanceRow = 0;
// uniform 성분 하나의 byte 수다.
inline constexpr usize DataRunComponentBytes = sizeof(uint32);

// 읽은 스크립트를 rows행 실행한다. 입자 열·uniform은 이름으로 채우고 읽는다.
struct DataRun : VmRun {
    DataRun(const PlumeCompiledScriptData& scriptIn, const PlumeDataSetLayout& layoutIn,
            usize rows) noexcept
        : VmRun(scriptIn.bytecode.View(), layoutIn, rows), script(scriptIn) {
    }

    void SetUniform(StringView name, uint32 component, uint32 bits) noexcept {
        for (const PlumeCompiledUniformData& uniform : script.uniforms) {
            if (uniform.name.View() == name) {
                SetSlot(uniform.firstSlot + component, bits);
                return;
            }
        }

        platform::Fatal("Plume data run uniform is missing");
    }

    const PlumeCompiledScriptData& script;
};

// uniform 하나의 근원이 읽은 형식 안에 있고 크기가 칸 수와 맞는지 판정한다(근원마다 한 번 —
// 06.12.13절 공용 fixture). 인스턴스 속성은 half 성분이 없고 float·int32 성분 수가 칸 수와 같아야
// 하고(이 틀은 half 열을 읽지 않는다), 즉시 상수 값은 칸 수 × 4 byte다. Engine·User는 표 안
// 번호, Unbound는 늘 맞다. 모르는 종류·어긋남은 판정 실패로 보고하고 거짓이다.
inline bool DataRunSourceFits(const PlumeCompiledUniformData& uniform,
                              const PlumeCompiledSystemData& data) noexcept {
    const PlumeUniformSource& source = uniform.source;
    const usize index = static_cast<usize>(source.index);
    switch (source.kind) {
    case PlumeUniformSourceKind::InstanceAttribute: {
        if (!Expect(source.index >= 0 && source.index < data.instanceLayout.VariableCount(),
                    "Plume data run instance source is out of range", __FILE__, __LINE__)) {
            return false;
        }

        const PlumeDataSetVariable variable = data.instanceLayout.Variable(source.index);
        return Expect(variable.halfCount == 0 &&
                          variable.floatCount + variable.int32Count == uniform.slotCount,
                      "Plume data run instance source size differs", __FILE__, __LINE__);
    }
    case PlumeUniformSourceKind::Engine:
        return Expect(source.index >= 0 && index < PlumeEngineConstants().Size(),
                      "Plume data run engine source is out of range", __FILE__, __LINE__);
    case PlumeUniformSourceKind::User:
        return Expect(source.index >= 0 && index < data.userNames.Size(),
                      "Plume data run user source is out of range", __FILE__, __LINE__);
    case PlumeUniformSourceKind::LiveConstant:
        return Expect(source.index >= 0 && index < data.liveConstants.Size() &&
                          data.liveConstants[index].value.Size() ==
                              uniform.slotCount * DataRunComponentBytes,
                      "Plume data run live constant size differs", __FILE__, __LINE__);
    case PlumeUniformSourceKind::Unbound:
        return true;
    default:
        return Expect(false, "Plume data run uniform source kind is unknown", __FILE__, __LINE__);
    }
}

// run의 uniform을 근원으로 채운다. instance는 인스턴스 속성을 읽을 시스템 갱신 실행이다(없으면
// 인스턴스 근원이 없어야 한다). values(kind, name, component)는 엔진 값(name = 엔진 상수 표 이름)과
// User 값(name = userNames 원소)의 bit다. 값 함수가 넷째 인자(int32 emitter — 엔진 값의 근원 이미터
// 번호, 없으면 −1)를 받으면 엔진 값에 넘긴다. Unbound는 0이다. 근원이 맞지
// 않으면(DataRunSourceFits가 판정 실패로 보고) 그 uniform 칸 전부를 0으로 둔다(읽은 형식이 시험
// 대상이다).
template <class Values>
void DataRunFill(DataRun& run, const PlumeCompiledSystemData& data, VmRun* instance,
                 Values&& values) noexcept {
    for (const PlumeCompiledUniformData& uniform : run.script.uniforms) {
        const PlumeUniformSource& source = uniform.source;
        const bool fits = DataRunSourceFits(uniform, data);
        for (uint32 component = 0; component < uniform.slotCount; ++component) {
            uint32 bits = 0;
            if (fits) {
                switch (source.kind) {
                case PlumeUniformSourceKind::InstanceAttribute: {
                    Need(instance != nullptr, "instance source without an instance run");
                    const PlumeDataSetVariable variable =
                        data.instanceLayout.Variable(source.index);
                    bits = variable.floatCount > 0
                               ? FloatBits(instance->OutFloat(variable.name, component,
                                                              DataRunInstanceRow))
                               : static_cast<uint32>(instance->OutInt(variable.name, component,
                                                                      DataRunInstanceRow));
                    break;
                }
                case PlumeUniformSourceKind::Engine: {
                    const StringView name = PlumeEngineConstants()[source.index].name;
                    // 값 함수가 이미터 번호도 받으면 넘긴다(이미터 값의 근원 이미터 — 없으면 −1).
                    if constexpr (requires {
                                      values(source.kind, name, component, source.emitter);
                                  }) {
                        bits = values(source.kind, name, component, source.emitter);
                    } else {
                        bits = values(source.kind, name, component);
                    }

                    break;
                }
                case PlumeUniformSourceKind::User:
                    bits = values(source.kind, data.userNames[source.index].View(), component);
                    break;
                case PlumeUniformSourceKind::LiveConstant:
                    platform::MemoryCopy(&bits,
                                         data.liveConstants[source.index].value.Data() +
                                             component * DataRunComponentBytes,
                                         DataRunComponentBytes);
                    break;
                default:
                    break;
                }
            }

            run.SetSlot(uniform.firstSlot + component, bits);
        }
    }
}

} // namespace rocks::plume_compiler_test
