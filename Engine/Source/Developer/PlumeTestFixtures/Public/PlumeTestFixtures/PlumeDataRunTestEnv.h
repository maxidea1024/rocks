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

// run의 uniform을 근원으로 채운다. instance는 인스턴스 속성을 읽을 시스템 갱신 실행이다(없으면
// 인스턴스 근원이 없어야 한다). values(kind, name, component)는 엔진 값(name = 엔진 상수 표 이름)과
// User 값(name = userNames 원소)의 bit다. Unbound는 0이다. 근원 크기(인스턴스 변수 성분 수·즉시
// 상수 값 byte)가 uniform 칸 수와 맞지 않거나 모르는 근원 종류는 판정 실패로 보고하고 그 칸을
// 0으로 둔다(읽은 형식이 시험 대상이다).
template <class Values>
void DataRunFill(DataRun& run, const PlumeCompiledSystemData& data, VmRun* instance,
                 Values&& values) noexcept {
    for (const PlumeCompiledUniformData& uniform : run.script.uniforms) {
        const PlumeUniformSource& source = uniform.source;
        for (uint32 component = 0; component < uniform.slotCount; ++component) {
            uint32 bits = 0;
            switch (source.kind) {
            case PlumeUniformSourceKind::InstanceAttribute: {
                Need(instance != nullptr, "instance source without an instance run");
                const PlumeDataSetVariable variable = data.instanceLayout.Variable(source.index);
                if (!Expect(variable.floatCount + variable.int32Count == uniform.slotCount,
                            "Plume data run instance source size differs", __FILE__, __LINE__)) {
                    break;
                }

                bits = variable.floatCount > 0
                           ? FloatBits(
                                 instance->OutFloat(variable.name, component, DataRunInstanceRow))
                           : static_cast<uint32>(
                                 instance->OutInt(variable.name, component, DataRunInstanceRow));
                break;
            }
            case PlumeUniformSourceKind::Engine:
                bits = values(source.kind, PlumeEngineConstants()[source.index].name, component);
                break;
            case PlumeUniformSourceKind::User:
                bits = values(source.kind, data.userNames[source.index].View(), component);
                break;
            case PlumeUniformSourceKind::LiveConstant: {
                const PlumeLiveConstant& constant = data.liveConstants[source.index];
                if (!Expect(constant.value.Size() == uniform.slotCount * DataRunComponentBytes,
                            "Plume data run live constant size differs", __FILE__, __LINE__)) {
                    break;
                }

                platform::MemoryCopy(&bits,
                                     constant.value.Data() + component * DataRunComponentBytes,
                                     DataRunComponentBytes);
                break;
            }
            case PlumeUniformSourceKind::Unbound:
                break;
            default:
                Expect(false, "Plume data run uniform source kind is unknown", __FILE__, __LINE__);
                break;
            }

            run.SetSlot(uniform.firstSlot + component, bits);
        }
    }
}

} // namespace rocks::plume_compiler_test
