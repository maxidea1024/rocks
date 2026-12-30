#include "../Private/PlumeSystemCompileKeyBytes.h"

#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <PlumeCompiler/PlumeSystemCompileEmitter.h>
#include <TestSupport/Test.h>

// PU8f5 다듬기 막기
// 시험이다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md 9.16.6절): 요청 이미터 칸
// attributesReadByPorts가 참이면 다듬기를 건너뛰고(UE bIgnoreParticleReadsForAttributeTrim 꺼짐),
// 무시를 켜거나 다듬기를 끄면 평소대로다. 칸은 그 이미터만 막는다. 컴파일 key는 다듬기가 켜지고
// 무시가 꺼졌을 때만 칸을 반영한다.
namespace plume_particle_read_trim_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;

namespace {

// 읽는 곳 없는 생성 속성이다(다듬기가 지운다).
constexpr StringView ReadTrimUnread = "Particles.Age";
constexpr uint64 ReadTrimOtherSlot = 1;

// 이미터 생성 Rate, 입자 생성 Age(읽는 곳 없음)를 쓰는 이미터다.
struct ReadTrimEmitter {
    explicit ReadTrimEmitter(PortScriptEnv& env) noexcept : emitter(env) {
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        emitter.Pass(emitter.emitterUpdate);
        emitter.WriteFloat(emitter.particleSpawn, ReadTrimUnread, SystemSpawnAge);
        emitter.Pass(emitter.particleUpdate);
    }

    SystemEmitterDoc emitter;
};

bool ReadTrimKept(const PlumeCompiledSystem& compiled, usize slot) noexcept {
    return static_cast<bool>(compiled.emitters[slot].particleLayout.FindVariable(ReadTrimUnread));
}

} // namespace

TEST(PlumeCompiler_AttributesReadByPorts) {
    PortScriptEnv env;
    for (const bool reads : {false, true}) {
        for (const bool trim : {false, true}) {
            for (const bool ignore : {false, true}) {
                ReadTrimEmitter source(env);
                ReadTrimEmitter other(env);
                PlumeSystemCompileEmitter emitters[] = {
                    source.emitter.Entry(0, SystemEmitterA),
                    other.emitter.Entry(ReadTrimOtherSlot, SystemEmitterB)};
                emitters[0].attributesReadByPorts = reads;
                SystemDoc system(env, true, StringView(), {}, false, 2);
                system.trim = trim;
                system.ignoreParticleReads = ignore;
                const PlumeCompiledSystem compiled = system.Compile(env, emitters);
                REQUIRE(compiled.succeeded);
                CHECK(compiled.messages.IsEmpty());
                // 다듬기를 켜고, 칸이 참이고 무시가 꺼졌을 때만 원천을 다듬지 않는다.
                const bool trimmed = trim && !(reads && !ignore);
                CHECK(ReadTrimKept(compiled, 0) == !trimmed);
                // 칸이 없는 이미터는 평소대로다.
                CHECK(ReadTrimKept(compiled, ReadTrimOtherSlot) == !trim);
            }
        }
    }
}

TEST(PlumeCompiler_AttributesReadByPortsKey) {
    // key는 다듬기가 켜지고 무시가 꺼졌을 때만 칸을 반영한다(결과가 바뀌는 경우만 — 9.16.6절).
    PortScriptEnv env;
    for (const bool trim : {false, true}) {
        for (const bool ignore : {false, true}) {
            // 같은 문서·요청에서 칸만 바꾼다(노드 id가 같아야 key를 견줄 수 있다).
            ReadTrimEmitter source(env);
            PlumeSystemCompileEmitter emitters[] = {source.emitter.Entry(0, SystemEmitterA)};
            SystemDoc system(env);
            system.trim = trim;
            system.ignoreParticleReads = ignore;
            Array<uint8> without(TestAllocator());
            Array<uint8> with(TestAllocator());
            REQUIRE(static_cast<bool>(plume_compiler_detail::WritePlumeSystemCompileKeyBytes(
                system.Request(env, emitters), without)));
            emitters[0].attributesReadByPorts = true;
            REQUIRE(static_cast<bool>(plume_compiler_detail::WritePlumeSystemCompileKeyBytes(
                system.Request(env, emitters), with)));
            bool sameKey = without.Size() == with.Size();
            for (usize index = 0; sameKey && index < with.Size(); ++index) {
                sameKey = without[index] == with[index];
            }

            CHECK(sameKey == !(trim && !ignore));
        }
    }
}

} // namespace plume_particle_read_trim_tests_file
