#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Plume/PlumeInterpolatedSpawnMode.h>
#include <PlumeCompiler/PlumeCompiledScript.h>

// 보간 생성 link다(Docs/Design/Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md 8.18.3절 link —
// UE ParticleSpawnScriptInterpolated의 생성 단계 + InterpolateParameters + 갱신 단계). 시스템
// 컴파일러만 쓴다.
//
// 사용 예:
//   if (auto linked = PlumeLinkInterpolatedSpawn(spawn, update, mode, slot, optimize); !linked) {
//       // linked.Error()로 메시지를 정한다.
//   }
namespace rocks::plume_compiler_detail {

// 결합한 link 입력 둘을 이어 한 프로그램을 만든다.
// - spawn: Spawn 문맥 입자 생성(uniformSources 결합 끝). 성공하면 ir·vm·uniforms·uniformSources·
//   optimizeStats가 link 결과로 바뀌고 linkSlots는 비며 role은 ParticleSpawnInterpolated다.
//   eventsWritten은 생성 쪽 이벤트(번호 그대로) 뒤에 갱신 쪽 이벤트(k → a + k, a = 생성 이벤트
//   수 — 08.21.3절)다. compileTags·compileTagsEditorOnly는 생성 쪽(갱신 쪽이 지운 이름·타입 뺌)
//   뒤에 갱신 쪽을 덮어 넣은 것이다(09.19.3절). 다른 필드(속성 목록·layout·메시지)는 그대로다.
//   실패하면 바뀌지 않는다. 두 쪽이 같은 이벤트를 쓰는지는 부르는 쪽이 먼저 막는다
//   (DuplicateEventWrite).
// - update: Update 문맥 입자 갱신(결합 끝).
// - mode: Interpolation 또는 RunUpdateScript(NoInterpolation이면 InvalidArgument).
// - emitter: slot 번호(link가 더하는 엔진 uniform 근원의 이미터).
// - optimize: 결과 IR 최적화 여부(요청 optimize).
// - names: 두 결과의 Name이 사는 등록표 pool이다(갱신 쪽 포트 원소의 "#n" 이름을 만든다).
// 성공하면 ports·externals도 합친 테이블이다(생성 쪽 그대로 + 갱신 쪽에만 있는 원소·선언 — 9.8.7절,
// 갱신 쪽 mapWrites는 버림).
// 오류: OutOfMemory, CapacityExceeded(IR·VM 한도·이벤트 데이터셋 합이 PlumeVmMaxDataSets 넘음·
// 합친 포트가 PlumeMaxScriptPorts·선언이 PlumeVmMaxExternals 넘음 — ScriptTooLarge), 그 밖
// (InvalidArgument 등 — link 입력 결함, InternalError로 알린다).
ROCKS_PLUMECOMPILER_API Result<void> PlumeLinkInterpolatedSpawn(PlumeCompiledScript& spawn,
                                                                const PlumeCompiledScript& update,
                                                                PlumeInterpolatedSpawnMode mode,
                                                                int32 emitter, bool optimize,
                                                                NamePool& names) noexcept;

} // namespace rocks::plume_compiler_detail
