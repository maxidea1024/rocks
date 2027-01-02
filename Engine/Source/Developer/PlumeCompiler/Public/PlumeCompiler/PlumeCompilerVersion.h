#pragma once

#include <Base/Types.h>

// Plume 컴파일러 의미 버전이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e4). 번역·최적화·백엔드가 같은 입력에 다른 결과를 내게 바뀌면
// 올린다. 컴파일 키(ComputePlumeSystemCompileKey)에 들어가 캐시·쿠킹 저장소의 옛 결과를 쓰지
// 않게 한다.
//
// 사용 예:
//   if (cachedVersion != PlumeCompilerVersion) { /* 다시 컴파일 */ }
namespace rocks {

// 3: 갱신만 읽는 입자 속성을 합성이 모으고 입자 생성이 기본값을 쓴다(06.12.13절 PU4f1b).
// 4: 갱신만 읽는 속성 기본값이 UE 순회(연결된 맵 읽기 binding)를 따르고, 갱신이 먼저 읽고 나중에
// 쓰는 속성도 생성 기본값을 쓴다(06.12.13절 PU4f1b 리뷰 반영).
// 5: 스크립트 변수 기본값 모드(Binding·FailIfPreviouslyNotSet)를 맵 읽기가 따른다(06.12.16절
// PU4f2c1).
// 6: binding 이름 컴파일 상수·입구 기본값 테이블·보이는 읽기의 숨은 기록 명시(06.12.16절 PU4f2c1
// 구현 리뷰 반영 — 24.40절).
// 7: 연결·저장 값 없는 호출 static 핀의 StaticSwitch 선택자가 피호출 static Input 기본값이다
// (06.12.7절 — 24.43절).
// 8: 연결된 Custom 기본값 핀을 읽는 자리에서 컴파일하고 Begin Defaults를 받는다(06.12.17절
// PU4f2d1a — 연결 없는 Custom은 Value).
// 9: 호출 입구가 맵 히스토리 차례로 기본값을 먼저 정하고(첫 접촉 핀·seed 난수 호출 번호·즉시
// 상수 차례), 생성 단계 속성이 Binding·연결 Custom을 받는다(06.12.17절 PU4f2d1b·PUD108).
// 10: 히스토리 걷기가 비활성 노드의 입력을 먼저 걷고, 맵 핀이 비어 있는 코드 노드의 입력은 걷지
// 않는다(06.12.17절 PU4f2d1b 구현 리뷰 반영 — 24.45절).
// 11: 데이터 포트 맵 읽기가 UnsupportedFeature(별칭 전 변수 이름)다(06.12.17절 PU4f2d3 — PU8 전).
// 생성 단계 속성의 Binding·연결 Custom 값이 쓴 속성이다(합성 layout에 든다 — PUD108).
// 12: 데이터 포트 값은 메시지 없는 막힌 포트 마커이고 포트 호출과 그 밖 소비 자리에서만
// UnsupportedFeature다. 입구 평가는 dataPort 변수를 건너뛰고, dataPort 출력의 기본값 그래프는
// 낮추지 않는다(06.12.19절 PUD112 — PU8 전).
// 13: 입자 갱신 단계 속성 읽기가 모드를 보지 않고(FailIfPreviouslyNotSet은 앞선 사슬 쓰기 — 생성
// 결과 attributesChainWritten), 미룬 속성이 즉시·미룸 묶음과 핀마다 그래프 모드로 정한 기본값을
// 남기며, 입자 생성 커밋이 binding을 즉시 묶음 속성의 커밋 값으로 푼다(06.12.20절 PUD116). 단계
// 결과에 컴파일 태그가 든다(PUD118).
// 14: clearEachFrame 구조체(PlumeSpawnInfo) 속성의 갱신 단계 데이터셋 입력이 타입 0이다(Initial·
// Previous·쓰지 않은 커밋 포함 — 06.12.23절 PUD124).
// 15: 시스템 단계(SystemSpawn·SystemUpdate)의 User.·Engine.Owner.·Engine.System.·Engine.Emitter.·
// Engine.<이미터>. 읽기가 데이터셋 1 인스턴스 매개변수 열이다(08.15절 PUD130 — 결과 parameters).
// 16: 보간 생성 이미터의 입자 생성이 생성·갱신 IR link 결과(역할 ParticleSpawnInterpolated, 이전
// 값 uniform — 08.18.3절 PUD141)이고, 엔진 상수 표에 Emitter.SpawnInterval·
// Emitter.InterpSpawnStartDt가 든다.
// 17: 이벤트 처리기 요청(처리기 검사·키 — 08.21.2절 PU5g1). 처리기·시뮬레이션 단계 출력 노드 겹침은
// (역할, stageId)로 비교한다.
// 18: 렌더러 이전 값 속성 합성(rendererPreviousAttributes — 10.12.4절 PU6a). 키에 늘 쓴다.
// 19: static 변수 기록(staticVariablesWritten·시스템 staticVariables — 10.17.2절 PU7d1), 같은
// 이름의 static·static 아닌 쓰기는 TypeMismatch, 형식 구역 StaticVariables.
// 20: 데이터 포트 컴파일(09.8절 PU8b1) — 포트 함수 호출이 IR 외부 함수 호출, 결과 ports·externals,
// 해석기 판(PlumeResolvedScript::version — 빈 판은 ScriptNotFound), 메시지 code 열 더함.
// 21: 포트 근원 풀이(09.9절 PU8c1 — 원소 source·시스템 portSources, 인스턴스 스크립트의 인스턴스
// 이름 포트 읽기가 Parameter 원소, 메시지 code 셋 더함).
// 22: 포트 class 선언 제한(09.14절 PU8f3 — classFlags의 User 선언·System 이름공간 오류, 메시지
// code 둘 더함).
// 23: 자기 속성을 읽는 포트 class(ReadsOwnerEmitterAttributes — 09.15.6절 PU8f4)를 쓰는 이미터는
// 다듬지 않음(요청 ignoreParticleReadsForTrim), key의 포트 class 기록에 classFlags.
// 24: 이미터 요청 attributesReadByPorts(09.16.6절 PU8f5 — 쿠킹이 판정한 포트 속성 읽기)면 다듬지
// 않음, 다듬기를 볼 때 key의 이미터 기록에 그 칸.
// 25: 입자 스크립트(생성·갱신·이벤트 처리기)가 이벤트를 쓰는 이미터는 다듬지 않음(06.12.11절
// 다듬기 5항 — 그동안 빠져 있던 규칙, UE TrimAttributes의 AdditionalDataSetWrites).
// 26: 태그 생성 포트 함수(09.19.3절 PU8g2 — 접두 → CompilerTagKey specifier, 입력마다 태그),
// 계산 값 태그가 앞 태그를 지움(PUD338), 연결 없는 포트 입력의 타입 편집기 기본값(PUD340), 보간
// 생성 link의 태그 합치기, 형식 판 10(CompileTags 구역), 메시지 code 하나 더함.
// 27: 폐기 스크립트 호출 경고 ScriptDeprecated(09.21.14절 PUD393), 메시지 칸 detail·suggestion
// (메시지 byte 판 3 — PUD397).
// 28: 합친 static 변수 기록의 scriptsDiffer(10.19.4.3절 PU6d2 — 형식 판 11).
// 29: GPU 이미터 kernel(08.27절 PU9b1 — HLSL 백엔드 원문·thread uniform 표, 형식 판 12 GpuKernels
// 구역), GPU 이미터의 UnsupportedTarget은 이벤트 처리기·백엔드 거부로 좁힘. HLSL 백엔드 원문이
// 바뀌면 이 판을 함께 올린다.
// 30: 포트 GPU 함수(08.28절 PU9g1 — 커브·curl noise 외부 호출, 원문 정의 PLUME_USES_PORTS·
// PLUME_PORT_WORDS·포트 include, 형식 판 13 포트 구역, 컴파일 키에 포트 GPU 서술).
// 31: 시뮬레이션 단계 요청(08.32절 PU10a1 — 이미터 요청 simStages·simStageLoops와 키 칸, 단계
// 검사 메시지 code 다섯 더함).
// 32: 시뮬레이션 단계 스크립트 번역·단계 결과 정보(08.32절 PU10a2a — 엔진 상수 넷, 단계 반복 정보
//     함수, 메시지 code 셋).
// 33: 시뮬레이션 단계 kernel·형식(08.32절 PU10a2b·PU10a2c — 단계 함수·퍼뮤테이션 블록 원문, 형식 판
//     14 단계 스크립트·단계·묶음 구역, 단계 UnsupportedFeature 없앰, 묶음 binding 검사).
// 34: 매개변수 컬렉션 컴파일(12.11절 PU11a1 — 결합 규칙 3a, 메시지 code 둘, 코드 노드의 컬렉션
//     타입, 보간 대상, 포트 근원 Collection, 형식 판 15, 컴파일 키의 읽는 컬렉션).
// 35: 시스템 단계가 읽는데 아무 스크립트도 쓰지 않는 자기 인스턴스 속성은 처음 값 0이고 메시지가
//     없음(06.12.11절 uniform 근원 4a, PUD553).
// 36: 매개변수 컬렉션 실행(12.12절 PU11a2 — 시스템 단계 NPC. 읽기는 인스턴스 매개변수, half 성분
//     타입 인스턴스 매개변수는 float 열, 형식 판 16).
inline constexpr uint32 PlumeCompilerVersion = 36;

} // namespace rocks
