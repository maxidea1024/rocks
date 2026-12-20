#pragma once

#include "PlumeRotationExpected.h"
#include "PlumeShapeLocationExpected.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// Shape Location golden 시험 틀이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f2 나눔과 host 모델"): 모듈 입력 쓰기(별칭 이름
// ShapeLocation.<입력> — 기본값과 다를 때만), 공통 static, 행마다 bit 비교와 분포 성질, 경우 사이
// 비교(행·seed). 모양마다 시험 파일이 함께 쓴다.
namespace rocks::plume_cook_test {

inline constexpr StringView SlPositionName = "Particles.Position";
inline constexpr StringView SlVectorName = "Particles.ShapeLocation.ShapeVector";
inline constexpr StringView SlShapePositionName = "Particles.ShapeLocation.ShapePosition";
inline constexpr StringView SlNormalName = "Particles.ShapeLocation.ShapeNormal";
inline constexpr StringView SlTangentName = "Particles.ShapeLocation.ShapeTangent";
inline constexpr StringView SlBitangentName = "Particles.ShapeLocation.ShapeBitangent";
// Output.ShapeLocation.IsEndcap*을 옮겨 읽는 입자 속성이다. 쓰는 곳은 MapSet_9 하나다(Cylinder
// Random·Surface Only·Use Endcaps 참만). 다른 경우는 쓰지 않은 Output 읽기라 기본값 거짓이다(번역기
// 읽기 규칙 7).
inline constexpr StringView SlEndcapTopName = "Particles.SlEndcapTop";
inline constexpr StringView SlEndcapBottomName = "Particles.SlEndcapBottom";
// 경계 허용 범위다(분포 성질 — 반지름·크기 비율).
inline constexpr float SlRadiusSlack = 1.0001f;

// 공통 변환 시험 엔진 값이다(06.12.19절 "PU4f2f4 공통 변환"): Apply Owner Scale binding, Rotation
// Quaternion binding, 입자 문맥 Spawn Group 기본값의 끝(Emitter.SpawnGroup), 갱신 단계 Shape Origin
// 기본값의 소유자 위치(Engine.Emitter.SimulationPosition은 번역 상수 — 월드 공간이면
// Engine.Owner.Position, 로컬 공간이면 0).
inline constexpr VmVec3 SlOwnerScale{{1.5f, 0.75f, 2.0f}};
inline constexpr VmQuat SlOwnerRotation{{0.2f, -0.3f, 0.4f, 0.8f}};
inline constexpr int32 SlSpawnGroup = 3;
inline constexpr VmVec3 SlOwnerPosition{{-5.0f, 9.0f, 30.0f}};
// Custom Transform Matrix binding(Engine.Owner.SystemLocalToWorld)은 회전 시험 Rotation Matrix
// 값이다(4행이 0이 아니라 TransformPosition의 이동이 드러난다). Rotation Matrix binding
// (Engine.Owner.SystemLocalToWorldNoScale)은 회전 시험 값 그대로 RotLocalToWorld다.
inline constexpr usize SlCustomMatrixSample = RotRotationMatrix;
inline constexpr usize SlRotationMatrix = RotLocalToWorld;

// 엔진 값이다: Uniform Count binding(Engine.ExecutionCount), Override 거짓 seed G, Every Frame
// 난수의 s2(Engine.System.TickCount — 0이 아니라 Every Frame을 받은 호출은 값이 갈린다), 공통 변환
// 값. 나머지(System 축·크기 없는 두 행렬)는 회전 시험 값이다.
inline uint32 SlValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine) {
        if (component == 0) {
            if (name == "Engine.ExecutionCount") {
                return static_cast<uint32>(SlExecutionCount);
            }

            if (name == "Engine.System.TickCount") {
                return static_cast<uint32>(BoxTickCount);
            }

            if (name == "Emitter.RandomSeed") {
                return static_cast<uint32>(SlEmitterSeed);
            }

            if (name == "Emitter.SpawnGroup") {
                return static_cast<uint32>(SlSpawnGroup);
            }
        }

        if (name == "Engine.Owner.Scale" && component < VmVector3) {
            return plume_compiler_test::FloatBits(SlOwnerScale.v[component]);
        }

        if (name == "Engine.Owner.Rotation" && component < VmVector4) {
            return plume_compiler_test::FloatBits(SlOwnerRotation.v[component]);
        }

        if (name == "Engine.Owner.SystemLocalToWorld" && component < RotMatrixComponents) {
            return plume_compiler_test::FloatBits(
                RotFormulaMatrix(SlCustomMatrixSample).m[component]);
        }

        if (name == "Engine.Owner.Position" && component < VmVector3) {
            return plume_compiler_test::FloatBits(SlOwnerPosition.v[component]);
        }
    }

    return RotValues(kind, name, component);
}

inline bool SlSameBits(const float* left, const float* right, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (plume_compiler_test::FloatBits(left[index]) !=
            plume_compiler_test::FloatBits(right[index])) {
            return false;
        }
    }

    return true;
}

inline bool SlSameVector(const VmVec3& left, const VmVec3& right) noexcept {
    return SlSameBits(left.v, right.v, VmVector3);
}

inline bool SlIsZero(const VmVec3& value) noexcept {
    return value.v[0] == 0.0f && value.v[1] == 0.0f && value.v[2] == 0.0f;
}

inline float SlLength(const VmVec3& value) noexcept {
    return platform::PlatformMath::Sqrt(VmDot(value.v, value.v, VmVector3));
}

// 기본값과 bit가 다르면 name(타입 type)에 value를 쓴다.
inline void SlWrite(BenchChain& chain, StringView name, StringView type, const float* value,
                    const float* base, usize count) noexcept {
    if (SlSameBits(value, base, count)) {
        return;
    }

    Array<uint8> bytes = plume_compiler_test::FloatBytes({value[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = plume_compiler_test::FloatBytes({value[index]});
        plume_compiler_test::Need(bytes.TryAppend(next.View()).IsOk(),
                                  "shape location bytes failed");
    }

    chain.Write(name, type, bytes);
}

// 정수형(int·bool·enum) 입력을 기본값과 다를 때 쓴다.
inline void SlWriteInt(BenchChain& chain, StringView name, StringView type, int32 value,
                       int32 base) noexcept {
    if (value != base) {
        chain.Write(name, type, plume_compiler_test::IntBytes({value}));
    }
}

// 앞 모듈의 Particles.Position 쓰기다(Shape Origin 기본값).
inline void SlWriteOrigin(BenchChain& chain, const VmVec3& origin) noexcept {
    chain.Write(SlPositionName, "position",
                plume_compiler_test::FloatBytes({origin.v[0], origin.v[1], origin.v[2]}));
}

// 모양 static과 f2 공통 static(변환 None·Apply, Fixed 거짓, Randomness Mode 0)을 저장한
// Shape Location 호출이다. 모양 안 static은 부르는 쪽이 더 저장한다.
inline Guid SlShapeCall(BenchFunctionEmitter& function, int32 shape, bool overrideSeed) noexcept {
    const Guid call = SlModuleCall(function);
    SlFixedTransform(function, call);
    function.SetInt(call, "Shape Primitive", shape);
    function.SetBool(call, "Fixed Random Seed", false);
    function.SetBool(call, "Override Seed", overrideSeed);
    function.SetInt(call, "Randomness Mode", 0);
    return call;
}

// 호출을 사슬 chain에 잇고 Output.ShapeLocation.IsEndcapTop·IsEndcapBottom을 입자 속성으로 옮긴다.
inline void SlFinishCallIn(BenchChain& chain, Guid call) noexcept {
    chain.Then(call);
    chain.Copy("Output.ShapeLocation.IsEndcapTop", SlEndcapTopName, "bool");
    chain.Copy("Output.ShapeLocation.IsEndcapBottom", SlEndcapBottomName, "bool");
}

// 호출을 생성 사슬에 잇는다.
inline void SlFinishCall(BenchFunctionEmitter& function, Guid call) noexcept {
    SlFinishCallIn(function.spawn, call);
}

// 행 row의 bool 속성 name이 flag인가(참은 정규 mask −1).
inline bool SlFlagIs(plume_compiler_test::DataRun& data, StringView name, usize row,
                     bool flag) noexcept {
    return data.OutInt(name, 0, row) == (flag ? VmTrue : 0);
}

inline bool SlFlagIs(BenchExecution& run, StringView name, usize row, bool flag) noexcept {
    return SlFlagIs(run.particleSpawn, name, row, flag);
}

// 행 row의 name 성분 셋이 value와 bit로 같은가.
inline bool SlRowIs(plume_compiler_test::DataRun& data, StringView name, usize row,
                    const VmVec3& value) noexcept {
    for (uint32 component = 0; component < VmVector3; ++component) {
        if (plume_compiler_test::FloatBits(data.OutFloat(name, component, row)) !=
            plume_compiler_test::FloatBits(value.v[component])) {
            return false;
        }
    }

    return true;
}

inline VmVec3 SlRow(plume_compiler_test::DataRun& data, StringView name, usize row) noexcept {
    VmVec3 out;
    for (uint32 component = 0; component < VmVector3; ++component) {
        out.v[component] = data.OutFloat(name, component, row);
    }

    return out;
}

inline VmVec3 SlRow(BenchExecution& run, StringView name, usize row) noexcept {
    return SlRow(run.particleSpawn, name, row);
}

// 시험 실행 조건이다(이미터 결정성·로컬 공간 마커, 모듈을 부르는 단계).
struct SlRunSetup {
    bool determinism = true;
    bool localSpace = false;
    // 참이면 모듈을 입자 갱신 사슬에서 부르고 갱신 실행 출력을 본다(06.12.19절 f4b).
    bool update = false;
};

// build(function)로 시험 호출을 만들고, expectRow(row, probes)의 기대값과 출력 여섯·IsEndcap 둘을
// 행마다 비교한 뒤 properties(run, row, 벡터, 법선, 접선)로 실행 출력의 분포 성질을 본다. vectors가
// 있으면 행마다 실행 모양 벡터를 담는다(경우 사이 비교). runSetup이 결정성·공간·단계를 정한다.
template <typename Build, typename ExpectRow, typename Properties>
void SlCheckWith(const SlRunSetup& runSetup, Build&& build, ExpectRow&& expectRow,
                 Properties&& properties, VmVec3* vectors = nullptr) noexcept {
    SlExpected expected[BenchRows];
    BenchProbeSetup setup;
    setup.determinism = runSetup.determinism;
    setup.localSpace = runSetup.localSpace;
    setup.values = SlValues;
    BenchWithProbes(
        setup, build,
        [&](FunctionProbes& probes) {
            for (usize row = 0; row < BenchRows; ++row) {
                expected[row] = expectRow(row, probes);
            }
        },
        [&](BenchExecution& run) {
            plume_compiler_test::DataRun& data =
                runSetup.update ? run.particleUpdate : run.particleSpawn;
            for (usize row = 0; row < BenchRows; ++row) {
                const SlExpected& wanted = expected[row];
                CHECK(SlRowIs(data, SlVectorName, row, wanted.vector));
                CHECK(SlRowIs(data, SlShapePositionName, row, wanted.position));
                CHECK(SlRowIs(data, SlPositionName, row, wanted.particle));
                CHECK(SlRowIs(data, SlNormalName, row, wanted.normal));
                CHECK(SlRowIs(data, SlTangentName, row, wanted.tangent));
                CHECK(SlRowIs(data, SlBitangentName, row, wanted.bitangent));
                CHECK(SlFlagIs(data, SlEndcapTopName, row, wanted.endcapTop));
                CHECK(SlFlagIs(data, SlEndcapBottomName, row, wanted.endcapBottom));
                const VmVec3 vector = SlRow(data, SlVectorName, row);
                properties(run, row, vector, SlRow(data, SlNormalName, row),
                           SlRow(data, SlTangentName, row));
                if (vectors != nullptr) {
                    vectors[row] = vector;
                }
            }
        });
}

// 이미터 결정성·월드 공간·생성 단계다(입자 seed가 행 번호).
template <typename Build, typename ExpectRow, typename Properties>
void SlCheck(Build&& build, ExpectRow&& expectRow, Properties&& properties,
             VmVec3* vectors = nullptr) noexcept {
    SlCheckWith(SlRunSetup{}, static_cast<Build&&>(build), static_cast<ExpectRow&&>(expectRow),
                static_cast<Properties&&>(properties), vectors);
}

// 행 셋의 벡터가 서로 다른가.
inline bool SlRowsDistinct(const VmVec3* vectors) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        for (usize other = row + 1; other < BenchRows; ++other) {
            if (SlSameVector(vectors[row], vectors[other])) {
                return false;
            }
        }
    }

    return true;
}

// 두 경우의 행 벡터가 모두 bit로 같은가.
inline bool SlRunsSame(const VmVec3* left, const VmVec3* right) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        if (!SlSameVector(left[row], right[row])) {
            return false;
        }
    }

    return true;
}

// 두 경우의 행 벡터가 모든 행에서 다른가.
inline bool SlRunsDiffer(const VmVec3* left, const VmVec3* right) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        if (SlSameVector(left[row], right[row])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::plume_cook_test
