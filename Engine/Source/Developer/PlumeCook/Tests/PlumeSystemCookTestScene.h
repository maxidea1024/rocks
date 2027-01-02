#pragma once

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageWriter.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <NodeGraph/NodeGraphModule.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSimulationStage.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCook/PlumeSystemCook.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

// PU5h3b2 시스템 쿠킹 시험 장면이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2). 패키지 정책 Registry 둘(에디터·쿠킹 로드)이
// 컴파일 틀(ScriptEnv)의 타입 표와 이름 pool을 함께 쓴다 — 처리기는 에셋 Registry의 이름 pool로
// 노드 등록표를 만들므로 그래프 Name이 같은 pool이어야 한다. 에셋: 시스템 패키지(시스템·이미터·버전
// — 이미터는 고르면 따로 패키지), 모듈 스크립트 패키지(Module.Accel → Particles.Age 모듈).
namespace rocks::plume_system_cook_test {

using namespace rocks::plume_compiler_test;

inline constexpr ContextId SystemCookEditorContext{0x504c534b45444954ull, 1};
inline constexpr ContextId SystemCookCookedContext{0x504c534b45444954ull, 2};
inline constexpr uint64 SystemCookIdHigh = 0x504c534b434f4f4bull;
inline constexpr uint64 SystemCookVersionHigh = 0x504c534b56455253ull;
// 에셋 id 아래 값이다.
inline constexpr uint64 SystemCookSystemLow = 1;
inline constexpr uint64 SystemCookEmitterLow = 2;
inline constexpr uint64 SystemCookScriptLow = 3;
// 버전 id 아래 값이다.
inline constexpr uint64 SystemCookEmitterVersionLow = 1;
inline constexpr uint64 SystemCookScriptVersionLow = 2;
inline constexpr uint64 SystemCookInlineVersionLow = 3;
inline constexpr uint64 SystemCookMissingVersionLow = 99;
inline constexpr StringView SystemCookProfile = "Windows";
inline constexpr uint32 SystemCookCookerVersion = 1;

inline AssetId SystemCookId(uint64 low) noexcept {
    return AssetId{Guid{SystemCookIdHigh, low}};
}

inline Guid SystemCookVersion(uint64 low) noexcept {
    return Guid{SystemCookVersionHigh, low};
}

// 장면 모양이다.
// PU8f5 ParticleRead 쿠킹 모양이다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md
// 9.16.11절 — secondEmitter와 함께). 둘째 이미터 B의 입자 생성이 읽는 곳 없는
// Particles.ReadMe를 쓰고(다듬기가 지울 속성), ParticleRead 포트 Input의 Get Num Particles를 아래
// 자리에서 Particles.ReadNum(이미터 판 attributesToPreserve가 남긴다)이나 System.ReadNum에 쓴다.
// 포트 기본값 원소(결합)는 시험이 둔다.
enum class SystemCookParticleRead : uint8 {
    None,
    OtherInA,     // 이미터 A 입자 갱신의 ReadB(Other B — 의존과 읽기가 함께 바뀐다)
    SelfInB,      // 이미터 B 입자 갱신의 ReadB(Self)
    SystemSpawn,  // 시스템 생성의 ReadSys(Other B)
    SystemUpdate, // 시스템 갱신의 ReadSys(Other B)
};

// 이미터 갱신이 User.CR에 거는 생성 호출이다(PU11c1b — 12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.7절, SystemCookShape::channelSpawn).
enum class SystemCookChannelSpawn : uint8 {
    None,
    Conditional,     // SpawnConditional(조건 핀은 channelSpawnCondition)
    Direct,          // SpawnDirect(VarName Count, VarType int)
    ScaleThenDirect, // ScaleSpawnCount(Value, float — Override) 뒤 SpawnDirect(Count)
    DirectBadVar,    // SpawnDirect(VarName Value, VarType float — SpawnDirect가 받지 않는 타입)
};

struct SystemCookShape {
    // 시스템 생성이 System.ExecutionState를 쓰는가(거짓이면 컴파일 Warning SystemStateNotWritten).
    bool writeSystemState = true;
    // 이미터 입자 생성이 모듈 스크립트를 부르는가와 그 호출의 버전 Guid(빈 Guid면 노출 버전).
    bool callScript = true;
    Guid callVersion{};
    // 이미터를 따로 패키지(대표 에셋)로 두는가와 slot이 고른 이미터 버전(빈 Guid면 노출 버전).
    bool separateEmitter = false;
    Guid slotVersion{};
    // hook 시험의 이어지지 않은 호출 노드다(시스템 그래프·스크립트 버전 그래프·이미터 버전 인라인
    // 스크립트 그래프).
    Span<const AssetId> systemCalls{};
    Span<const AssetId> scriptCalls{};
    Span<const AssetId> inlineCalls{};
    // 컬렉션 태그 시험의 이어지지 않은 읽기 노드다(이름마다 float MapGet 하나 — 시스템 그래프·
    // 이미터 버전 그래프·스크립트 버전 그래프·이미터 버전 인라인 스크립트 그래프,
    // Docs/Design/Plume/ 12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.12절).
    Span<const StringView> systemReads{};
    Span<const StringView> emitterReads{};
    Span<const StringView> scriptReads{};
    Span<const StringView> inlineReads{};
    // 비지 않으면 입자 갱신이 이 float 매개변수(NPC.<namespace>.<이름>)를 읽어
    // Particles.Collected에 쓴다(컬렉션 쿠킹 끝에서 끝 시험 — 쿠킹 attribute 다듬기를 끈다).
    StringView collectionRead{};
    // 시스템 패키지 id 아래 값이다(로드 시험이 한 매니페스트에 시스템 둘을 둔다).
    uint64 systemLow = SystemCookSystemLow;
    // slot의 이미터 참조를 비워 두는가다(이미터 없음 진단).
    bool emptySlot = false;
    // 이미터 생성이 static int Emitter.MeshLod에 meshLod를 쓰는가다(PU7d1 LOD 값 시험 — 시스템
    // 기록은 <이미터 이름>.MeshLod).
    bool writeMeshLod = false;
    int32 meshLod = 0;
    // 이미터 생성이 static bool Emitter.Show에 showValue를 쓰는가다(PU6d2 렌더러 쿠킹 제외 시험 —
    // 시스템 기록은 <이미터 이름>.Show, writeMeshLod와 함께 고르지 않는다).
    bool writeShow = false;
    bool showValue = false;
    // 객체 User 선언 둘(User.Thing object·User.Mesh staticMesh — 기본 객체 없음)을 두는가다(PU7d3b
    // 컴포넌트 객체 override 로드 시험).
    bool objectUsers = false;
    // PU8c2 포트 객체 모양이다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.9절).
    // 시험 포트를 catalog보다 먼저 넣은 장면(PortCookScene)에서만 고른다. 하나라도 고르면 쿠킹
    // attribute 다듬기를 끈다(포트 읽기 결과를 받는 입자 attribute를 다른 곳이 읽지 않는다).
    // - systemPort: 시스템 갱신이 포트 Input SystemFx를 Scale해 System.F0에 쓴다.
    // - emitterPort: 입자 갱신이 포트 Input EmitterFx·EmitterGx(기본값 원소를 두지 않는 노드)를
    //   Scale해 Particles.PortA·PortB에 쓰고, 어디에도 잇지 않은 포트 Input EmitterUnused를 둔다.
    // - modulePort: 모듈 스크립트가 Module.Accel 대신 노출하지 않은 포트 Input ModuleFx를 Scale해
    //   Particles.Age에 쓴다(callScript와 함께 — 스크립트 주인 기본값).
    // - userPort: User.Px(시험 포트 타입) 선언과 빈 객체 원소를 두고 입자 갱신이 User.Px를 Scale해
    //   Particles.PortUser에 쓴다.
    // - userTickPort: userPort와 함께 — User.Px를 Tick 시험 포트 타입으로 두고 입자 갱신이
    //   InitCount를 Particles.PortUser에 쓴다(포트 tick 그룹 시험 — 9.10.8절).
    // - userArrayPort: userPort와 함께 — User.Px를 배열 포트 userArrayType(값 타입
    // userArrayValue)으로
    //   두고 입자 갱신이 Get(Index 0)을 Particles.PortUser에, Length를 Particles.PortLength에 쓴다
    //   (PU8f2 — 9.13.9절). userArrayEmitterAdd면 spawnCount와 함께 이미터 갱신이 프레임마다
    //   Add(Value 기본값)를 한 번 부른다(스크립트 수정 사본 시험). userArrayUnused면 어느
    //   스크립트도 읽지 않는 배열 선언 User.Unused를 마지막 객체 선언으로 더한다(User 근원이 아님).
    // - userCurvePort: User.Cv(CurvePort) 선언을 더하고 입자 갱신이 SampleCurve(X 기본값)를
    //   Particles.PortCurve에 쓴다(값만 바꾸는 갱신 시험 — 9.13.9절).
    bool systemPort = false;
    bool emitterPort = false;
    bool modulePort = false;
    bool userPort = false;
    bool userTickPort = false;
    bool userArrayPort = false;
    StringView userArrayType = "FloatArrayPort";
    StringView userArrayValue = "float";
    bool userArrayEmitterAdd = false;
    bool userArrayUnused = false;
    bool userCurvePort = false;
    // 둘째 이미터 slot B(id StageEmitterId(1) — 시스템 하위 이미터 B, 판 V1)를 더하는가다(포트
    // 이미터 의존 쿠킹 시험 — 9.10.8절). 이미터 생성·갱신·입자 생성은 통과이고, 입자 갱신은 포트
    // Input EmitterFx(secondPortNode)를 Scale해 Particles.PortA에 쓴다(PortCookScene에서만).
    bool secondEmitter = false;
    // slot A를 GPU 이미터로 두고 시뮬레이션 단계 하나(SystemCookStageName)가 포트 Input
    // EmitterFx(stagePortNode)를 Scale해 Particles.PortA에 쓰는가다(단계 스크립트 포트 의존 —
    // 08.32.9.1절, PortCookScene에서만, emitterPort와 함께 고르지 않는다).
    bool stagePort = false;
    // 0보다 크면 slot A 이미터 갱신이 Emitter.Info 생성 정보(프레임마다 이 수)를 쓴다(PU8d2b 쿠킹
    // 실행 시험 — 09.10-Pu8dPortRuntime.ko.md 9.10.9절). 0이면 생성하지 않는다.
    int32 spawnCount = 0;
    // 입자 갱신이 sprite 포트 Input SpriteInfo(spriteInfoNode)의 IsValid·GetSubUVDetails를
    // Particles.InfoValid·InfoSubImage에, mesh 포트 Input MeshInfo(meshInfoNode)의 GetNumMeshes·
    // GetMeshLocalBounds(번호 0)를 Particles.InfoCount·InfoSize에 쓰는가다(PU8f3 렌더러 정보 쿠킹
    // 시험 — 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.12절). 렌더러와 기본값 원소는 시험이 둔다.
    bool rendererInfoPort = false;
    // User.EX(ExportPort)·User.H(object — handler 매개변수) 선언을 더하고 입자 갱신이
    // ExportParticleData(Store Data 참, 상수 Position·Size·Velocity — SystemCookExport*)를
    // 부르는가다 (PU8f4 World 전달 시험 — 09.15-Pu8f4ExportPort.ko.md 9.15.11절). 기본 객체는
    // 시험이 둔다.
    bool userExportPort = false;
    // User.Draw(DebugDrawPort) 선언을 더하고 이미터 갱신(시스템 스크립트 안 이미터 단계)이
    // DrawLinePersistent(Identifier Draw, 상수 Start·End·Color — SystemCookDebugDraw*)를 부르는가다
    // (PU8g2 끝에서 끝 — 09.19-Pu8g2DebugDrawPort.ko.md 9.19.11절, PUD333). spawnCount와 함께
    // 고른다(이미터가 살아 있게). 기본 객체는 시험이 둔다. DebugDrawPort는 EnginePlume 포트라
    // EnginePlume 포트를 먼저 등록한 장면에서만 고른다.
    bool userDebugDraw = false;
    // User.SM(StaticMeshPort) 선언을 더하고 입자 갱신이 GetVertexCount를
    // Particles.MeshCount(int)에, RandomTriangle(비결정 RandInfo) → GetTriangleWS 위치를
    // Particles.MeshPos(position)에 쓰는가다 (PU8g3b 끝에서 끝 —
    // 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.13절 "쿠킹·끝에서 끝"). spawnCount와 함께
    // 고른다. 기본 객체는 시험이 둔다. StaticMeshPort는 EnginePlume 포트라 EnginePlume 포트를 먼저
    // 등록한 장면에서만 고른다.
    bool userStaticMesh = false;
    // userStaticMesh에 더해 두 번째 StaticMesh User 포트 User.SM2의 GetVertexCount를
    // Particles.MeshCount2에 쓰는가다(같은 기본 메시를 둔 포트 둘의 로드 의존 중복 제거 시험).
    bool secondUserStaticMesh = false;
    // User.SK(SkeletalMeshPort) 선언을 더하고 입자 갱신이 GetVertexCount를
    // Particles.MeshCount(int)에, RandomTriCoord(비결정 RandInfo) → GetSkinnedTriangleDataWS 위치를
    // Particles.MeshPos(position)에, GetSkinnedBoneDataWS(뼈 SystemCookSkeletalMeshBone) 위치를
    // Particles.BonePos(position)에 쓰는가다 (PU8g4c 끝에서 끝 —
    // 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "쿠킹·끝에서 끝"). spawnCount와 함께
    // 고른다. 기본 객체는 시험이 둔다. EnginePlume 포트를 먼저 등록한 장면에서만 고른다.
    bool userSkeletalMesh = false;
    // User.Col(CollisionQueryPort) 선언을 더하고 입자 갱신이 동기 질의(SystemCookCollision* — 상수
    // 시작·끝·채널)의 CollisionValid·CollisionPosWorld를 Particles.SyncValid·SyncPos에, 비동기
    // 질의(PreviousFrameQueryID = Particles.QueryId)의 NextFrameQueryID·CollisionValid·
    // CollisionPosWorld·CollisionMaterialFriction을 Particles.QueryId·AsyncValid·AsyncPos·
    // AsyncFriction에 쓰는가다(PU8g5c 끝에서 끝·흐름 시험 — 09.22-Pu8g5CollisionQueryPort.ko.md
    // 9.22.8절). spawnCount와 함께 고른다. 기본 객체는 시험이 둔다. EnginePlume 포트를 먼저 등록한
    // 장면에서만 고른다.
    // - collisionSecondCall: 갱신 스크립트의 둘째 비동기 호출이 Particles.QueryId2를 지난 번호로
    // 받고
    //   새 번호를 쓴다(한 스크립트 두 호출의 번호 시험).
    // - collisionSpawnCall: 입자 생성 스크립트의 비동기 호출(지난 번호 0)이 새 번호를
    //   Particles.SpawnQueryId에 쓴다(생성·갱신 두 스크립트의 번호 시험).
    bool userCollisionQuery = false;
    bool collisionSecondCall = false;
    // User.CW(ChannelWritePort) 선언을 더하고 입자 갱신이 Append(가변 입력 Value = 상수
    // SystemCookChannelValue, Where = Particles.Position, Count = 상수 SystemCookChannelCount)의
    // Success를 Particles.WriteOk에 쓰는가다(PU11c1a — 12-GameplayIntegration/
    // 12.15-Pu11c1ChannelPorts.ko.md 12.15.11절). channelMissingPin이면 채널에 없는 가변 입력
    // Missing(float)을 더한다. 기본 객체는 시험이 둔다. EnginePlume 포트를 먼저 등록한 장면에서만
    // 고른다.
    bool userChannelWrite = false;
    bool channelMissingPin = false;
    // User.CR(ChannelReadPort) 선언을 더하고 입자 갱신이 Num을 Particles.ChannelNum에, Read(Index
    // 0)의 Success·Value·Where를 Particles.ReadOk·ReadValue·ReadWhere에, Consume의 Index·Count를
    // Particles.ConsumeIndex·ConsumeCount에 쓰는가다.
    bool userChannelRead = false;
    // 이미터 갱신의 생성 호출과 그 입력이다(userChannelRead가 필요 — Emitter ID는
    // Engine.Emitter.ID). None이 아니면 입자 생성이 GetNDCSpawnData(Engine.Emitter.ID,
    // Engine.ExecIndex)를 Particles.NdcIndex·NdcSpawnIndex·NdcSpawnCount에 쓴다. Mode·Operator는
    // PlumeChannelSpawnMode·PlumeConditionalOperator 값이고, Conditional의 조건은
    // channelSpawnCondition이면 가변 입력 Value(float) = channelConditionValue다.
    SystemCookChannelSpawn channelSpawn = SystemCookChannelSpawn::None;
    int32 channelSpawnMode = 0;
    // ScaleThenDirect의 ScaleSpawnCount Mode(PlumeChannelSpawnScaleMode 값)다.
    int32 channelScaleMode = 0;
    int32 channelSpawnOperator = 0;
    int32 channelSpawnMin = 1;
    int32 channelSpawnMax = 1;
    bool channelSpawnEnable = true;
    bool channelSpawnCondition = false;
    float channelConditionValue = 0.0f;
    bool collisionSpawnCall = false;
    // ParticleRead 읽기 자리다(위 SystemCookParticleRead — None이 아니면 secondEmitter도 고른다).
    // 다듬기 끄기는 하지 않는다(다듬기 막기를 보는 모양이다).
    SystemCookParticleRead particleRead = SystemCookParticleRead::None;
};

inline constexpr StringView SystemCookObjectThingName = "User.Thing";
inline constexpr StringView SystemCookObjectMeshName = "User.Mesh";

inline constexpr StringView SystemCookMeshLodName = "Emitter.MeshLod";
inline constexpr StringView SystemCookShowName = "Emitter.Show";

// PU8c2 포트 모양의 이름이다.
inline constexpr StringView SystemCookSystemPortName = "SystemFx";
inline constexpr StringView SystemCookEmitterPortName = "EmitterFx";
// stagePort 모양의 단계 이름·id다.
inline constexpr StringView SystemCookStageName = "Sample";
inline constexpr uint64 SystemCookStageHigh = 0x57A6;
inline constexpr uint64 SystemCookStageLow = 0xC00C;
inline constexpr StringView SystemCookEmitterBareName = "EmitterGx";
inline constexpr StringView SystemCookEmitterUnusedName = "EmitterUnused";
inline constexpr StringView SystemCookModulePortName = "ModuleFx";
inline constexpr StringView SystemCookUserPortName = "User.Px";
inline constexpr StringView SystemCookPortTypeName = "PlumeFixturePort";
inline constexpr StringView SystemCookTickPortTypeName = "PlumeFixtureTickPort";
// PU8f2 배열·커브 User 포트 모양의 이름이다(배열은 User.Px 자리, 커브는 따로 User.Cv).
inline constexpr StringView SystemCookArrayMemberPin = "Array interface";
inline constexpr StringView SystemCookCurveUserName = "User.Cv";
inline constexpr StringView SystemCookCurvePortTypeName = "CurvePort";
inline constexpr StringView SystemCookCurveMemberPin = "Curve";
inline constexpr StringView SystemCookUnusedArrayName = "User.Unused";
// PU8f3 렌더러 정보 포트 모양의 이름이다(9.14.1절 — 멤버 핀은 UE 첫 입력 이름).
inline constexpr StringView SystemCookSpriteInfoName = "SpriteInfo";
inline constexpr StringView SystemCookMeshInfoName = "MeshInfo";
inline constexpr StringView SystemCookSpriteInfoTypeName = "SpriteRendererInfoPort";
inline constexpr StringView SystemCookMeshInfoTypeName = "MeshRendererInfoPort";
inline constexpr StringView SystemCookSpriteInfoMemberPin = "SpriteRendererInfo";
inline constexpr StringView SystemCookMeshInfoMemberPin = "MeshRendererInfo";
// PU8f4 Export 포트 모양의 이름·상수 입력이다(9.15.2절 — 멤버 핀은 UE 첫 입력 이름).
inline constexpr StringView SystemCookExportUserName = "User.EX";
inline constexpr StringView SystemCookExportHandlerName = "User.H";
inline constexpr StringView SystemCookExportTypeName = "ExportPort";
inline constexpr StringView SystemCookExportMemberPin = "Export interface";
inline constexpr int32 SystemCookExportStore = -1;
inline constexpr float SystemCookExportPosition[] = {1.0f, 2.0f, 3.0f};
inline constexpr float SystemCookExportSize = 4.0f;
inline constexpr float SystemCookExportVelocity[] = {5.0f, 6.0f, 7.0f};
// PU8g2 DebugDraw 모양의 이름·상수 입력이다(9.19.2절 — 멤버 핀은 UE 첫 입력 이름).
inline constexpr StringView SystemCookDebugDrawUserName = "User.Draw";
inline constexpr StringView SystemCookDebugDrawTypeName = "DebugDrawPort";
inline constexpr StringView SystemCookDebugDrawMemberPin = "DebugDrawInterface";
inline constexpr StringView SystemCookDebugDrawFunction = "DrawLinePersistent";
inline constexpr StringView SystemCookDebugDrawIdentifier = "Draw";
inline constexpr float SystemCookDebugDrawStart[] = {10.0f, 20.0f, 30.0f};
inline constexpr float SystemCookDebugDrawEnd[] = {40.0f, -50.0f, 60.0f};
inline constexpr float SystemCookDebugDrawColor[] = {1.0f, 0.0f, 0.0f, 1.0f};
// PU8g3b StaticMesh 모양의 이름이다(9.20.2절 — 멤버 핀 StaticMesh). RandInfo는 Seed3 = −1(비결정 —
// 행마다 다른 값)이다.
inline constexpr StringView SystemCookStaticMeshUserName = "User.SM";
inline constexpr StringView SystemCookStaticMeshSecondUserName = "User.SM2";
inline constexpr StringView SystemCookStaticMeshTypeName = "StaticMeshPort";
inline constexpr StringView SystemCookStaticMeshMemberPin = "StaticMesh";
inline constexpr StringView SystemCookMeshCountName = "Particles.MeshCount";
inline constexpr StringView SystemCookMeshPositionName = "Particles.MeshPos";
inline constexpr StringView SystemCookMeshSecondCountName = "Particles.MeshCount2";
inline constexpr int32 SystemCookStaticMeshSeed3 = -1;
// PU8g4c SkeletalMesh 모양의 이름이다(9.21.2절 — 멤버 핀 SkeletalMesh). 읽는 뼈는 1번(쿠킹 메시의
// leg — skeletal_mesh_package_test::PackageLeg)이다.
inline constexpr StringView SystemCookSkeletalMeshUserName = "User.SK";
inline constexpr StringView SystemCookSkeletalMeshTypeName = "SkeletalMeshPort";
inline constexpr StringView SystemCookSkeletalMeshMemberPin = "SkeletalMesh";
inline constexpr StringView SystemCookBonePositionName = "Particles.BonePos";
inline constexpr int32 SystemCookSkeletalMeshBone = 1;
// PU8f5 ParticleRead 모양의 이름이다(9.16.1절 — 멤버 핀은 UE 첫 입력 이름).
// PU8g5c CollisionQuery 모양의 이름·상수 입력이다(9.22.2절 — 멤버 핀 CollisionQuery). 질의는
// 효과 원점 위(시뮬레이션 좌표 Start)에서 아래(End)로 Visibility 채널로 쏜다.
inline constexpr StringView SystemCookCollisionUserName = "User.Col";
inline constexpr StringView SystemCookCollisionTypeName = "CollisionQueryPort";
inline constexpr StringView SystemCookCollisionMemberPin = "CollisionQuery";
inline constexpr float SystemCookCollisionStart[] = {0.0f, 0.0f, 500.0f};
inline constexpr float SystemCookCollisionEnd[] = {0.0f, 0.0f, -500.0f};
inline constexpr int32 SystemCookCollisionChannel = 3;
inline constexpr StringView SystemCookSyncValidName = "Particles.SyncValid";
inline constexpr StringView SystemCookSyncPositionName = "Particles.SyncPos";
inline constexpr StringView SystemCookQueryIdName = "Particles.QueryId";
inline constexpr StringView SystemCookAsyncValidName = "Particles.AsyncValid";
inline constexpr StringView SystemCookAsyncPositionName = "Particles.AsyncPos";
inline constexpr StringView SystemCookAsyncFrictionName = "Particles.AsyncFriction";
inline constexpr StringView SystemCookSecondQueryIdName = "Particles.QueryId2";
inline constexpr StringView SystemCookSpawnQueryIdName = "Particles.SpawnQueryId";
// PU11c1a 채널 포트 모양의 이름·상수다(12.15.5·12.15.6절 — 멤버 핀은 UE 첫 입력 이름).
inline constexpr StringView SystemCookChannelWriteUserName = "User.CW";
inline constexpr StringView SystemCookChannelWriteTypeName = "ChannelWritePort";
inline constexpr StringView SystemCookChannelWriteMemberPin = "DataChannelWrite";
inline constexpr StringView SystemCookChannelReadUserName = "User.CR";
inline constexpr StringView SystemCookChannelReadTypeName = "ChannelReadPort";
inline constexpr StringView SystemCookChannelReadMemberPin = "DataChannelRead";
inline constexpr float SystemCookChannelValue = 2.5f;
inline constexpr int32 SystemCookChannelCount = 7;
inline constexpr StringView SystemCookWriteOkName = "Particles.WriteOk";
inline constexpr StringView SystemCookChannelNumName = "Particles.ChannelNum";
inline constexpr StringView SystemCookReadOkName = "Particles.ReadOk";
inline constexpr StringView SystemCookReadValueName = "Particles.ReadValue";
inline constexpr StringView SystemCookReadWhereName = "Particles.ReadWhere";
inline constexpr StringView SystemCookConsumeIndexName = "Particles.ConsumeIndex";
inline constexpr StringView SystemCookConsumeCountName = "Particles.ConsumeCount";
inline constexpr StringView SystemCookNdcIndexName = "Particles.NdcIndex";
inline constexpr StringView SystemCookNdcSpawnIndexName = "Particles.NdcSpawnIndex";
inline constexpr StringView SystemCookNdcSpawnCountName = "Particles.NdcSpawnCount";
inline constexpr StringView SystemCookParticleReadTypeName = "ParticleReadPort";
inline constexpr StringView SystemCookParticleReadMemberPin = "Particle Reader";
inline constexpr StringView SystemCookReadEmitterName = "ReadB";
inline constexpr StringView SystemCookReadSystemName = "ReadSys";
inline constexpr StringView SystemCookReadMeName = "Particles.ReadMe";
inline constexpr StringView SystemCookReadNumName = "Particles.ReadNum";
inline constexpr StringView SystemCookSystemReadNumName = "System.ReadNum";
inline constexpr float SystemCookReadMeValue = 1.0f;

// 등록된 Plume 포트 타입이다(없으면 Fatal — 엔진 포트는 Plume 모듈이 등록한다).
inline PlumeTypeId SystemCookPortType(StringView name) noexcept {
    auto found = PlumeTypeRegistry::Find(name);
    Need(static_cast<bool>(found), "Plume cook test port type is not registered");
    return found.Value();
}

// 포트 모양의 Scale 사슬 하나다: from(pin) → Scale → set{target float}을 front 사슬 끝에 잇고
// front를 set으로 옮긴다.
inline void SystemCookScaleInto(ScriptDoc& doc, Guid& front, StringView& frontPin, Guid from,
                                StringView pin, StringView target) noexcept {
    const Guid scale = PortCall(doc, PlumeEnsureFixturePorts().port, "Scale");
    const Guid set = doc.MapSet({{target, "float"}});
    doc.Connect(from, pin, scale, "Fixture");
    doc.Connect(scale, "result", set, target);
    doc.Connect(front, frontPin, set, "Source");
    front = set;
    frontPin = "Dest";
}

// 생성 정보 값 byte다(Count int, InterpStartDt float, IntervalDt float, SpawnGroup int — 시각은 0).
inline Array<uint8> SystemCookSpawnInfoBytes(int32 count) noexcept {
    constexpr float NoTime = 0.0f;
    constexpr int32 FirstGroup = 0;
    Array<uint8> bytes = IntBytes({count});
    const Array<uint8> floats = FloatBytes({NoTime, NoTime});
    const Array<uint8> groups = IntBytes({FirstGroup});
    Need(static_cast<bool>(bytes.TryAppend(floats.View())) &&
             static_cast<bool>(bytes.TryAppend(groups.View())),
         "spawn info bytes failed");
    return bytes;
}

// 처리기 출력이다.
struct SystemCookOut {
    explicit SystemCookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// 이미 연 패키지를 돌려주는 의존 열기다(그 밖 id는 NotFound).
class SystemCookOpener final : public CookDependencyOpener {
public:
    // 가장 많이 쓰는 시험은 Mesh static bool 쌍(머티리얼 둘·메시·파생 instance 둘 = 5)이다.
    static constexpr uint32 MaxEntries = 8;

    void Add(AssetId asset, ObjectHandle package) noexcept {
        Need(count_ < MaxEntries, "opener is full");
        assets_[count_] = asset;
        packages_[count_++] = package;
    }

    // 모르는 id는 NotFound이고 진단 code를 MissingFile로 채운다(처리기가 opener 진단을 그대로
    // 넘기는지 시험이 본다).
    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        ++opened;
        for (uint32 index = 0; index < count_; ++index) {
            if (assets_[index] == id) {
                return Result<ObjectHandle>::Success(packages_[index]);
            }
        }

        if (failure != nullptr) {
            failure->code = AssetDiagnosticCode::MissingFile;
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    uint32 opened = 0;

private:
    AssetId assets_[MaxEntries] = {};
    ObjectHandle packages_[MaxEntries] = {};
    uint32 count_ = 0;
};

// 호출 노드다(모듈 꼴 — Source 맵 입력·Dest 맵 출력, version은 scriptVersion).
inline Guid SystemCookCall(ScriptDoc& doc, AssetId script, Guid version) noexcept {
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern("Accel");
    properties.script = script;
    properties.scriptVersion = version;
    doc.env.Pins(properties.inputs, {{"Source", "parameterMap"}});
    doc.env.Pins(properties.outputs, {{"Dest", "parameterMap"}});
    return doc.Add(PlumeNodeKind::Call, properties);
}

// 이어지지 않은 호출 노드들이다(hook 시험).
inline void SystemCookLooseCalls(ScriptDoc& doc, Span<const AssetId> calls) noexcept {
    for (const AssetId call : calls) {
        (void)SystemCookCall(doc, call, Guid{});
    }
}

// 이어지지 않은 float 읽기 노드들이다(컬렉션 태그 시험).
inline void SystemCookLooseReads(ScriptDoc& doc, Span<const StringView> reads) noexcept {
    for (const StringView read : reads) {
        (void)doc.MapGet({{read, "float"}});
    }
}

struct SystemCookScene {
    SystemCookScene() noexcept
        : bulk(env.allocator), profile(env.allocator), entry(env.allocator),
          processor(env.allocator) {
        ready = RegisterAssetRuntimeTypes(env.modules).IsOk() &&
                nodegraph::RegisterNodeGraphTypes(env.modules).IsOk() &&
                RegisterPlumeTypes(env.modules).IsOk() &&
                profile.id.TryAssign(SystemCookProfile).IsOk();
        RegistryOptions options;
        options.names = &env.names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                                       SystemCookEditorContext, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                                        SystemCookCookedContext, options);
        if (made && other) {
            editor = Move(made.Value());
            cooked = Move(other.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr;
    }

    ~SystemCookScene() noexcept {
        systemPackage.Reset();
        emitterPackage.Reset();
        scriptPackage.Reset();
        loadedPackage.Reset();
        if (editor.Get() != nullptr) {
            CHECK(static_cast<bool>(editor->Shutdown(editor->OwnerAccess())));
        }

        if (cooked.Get() != nullptr) {
            CHECK(static_cast<bool>(cooked->Shutdown(cooked->OwnerAccess())));
        }

        editor.Reset();
        cooked.Reset();
    }

    ObjectRegistry& Objects() noexcept {
        return *editor;
    }

    ObjectAccessContext Access() const noexcept {
        return editor->OwnerAccess();
    }

    // id 패키지와 그 대표 에셋(type)을 만든다.
    ObjectHandle NewRepresentative(AssetId id, TypeId type, RootRef<Package>& root) noexcept {
        ConstructionContext transaction(Objects(), Access());
        auto made = NewPackage(transaction, id, PackageKind::Editor);
        Need(static_cast<bool>(made), "package was not made");
        auto created = NewRepresentativeAsset(transaction, made.Value(), type);
        ObjectHandle handles[1] = {made.Value()};
        RootRef<Object> roots[1];
        Need(created &&
                 transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)),
             "representative asset was not made");
        auto pinned = Objects().TryPin<Package>(Access(), made.Value());
        Need(static_cast<bool>(pinned), "package was not pinned");
        root = Move(pinned.Value());
        return created.Value();
    }

    template <class T>
    ObjectHandle NewInner(ObjectHandle outer, StringView name) noexcept {
        auto made = Objects().NewObject<T>(Access(), TypeIdOf<T>(), outer, name);
        Need(static_cast<bool>(made), "inner object was not made");
        return made.Value().Handle();
    }

    template <class T>
    T& At(ObjectHandle handle) noexcept {
        auto borrow = Objects().Resolve<T>(Access(), handle);
        Need(static_cast<bool>(borrow), "object was not resolved");
        auto pointer = borrow.Value().Get();
        Need(static_cast<bool>(pointer), "object was not read");
        return *pointer.Value();
    }

    // owner Borrow를 쥔 채 run(owner 값)을 부른다(Registry 컨테이너 변경은 owner Borrow가
    // 필요하다).
    template <class Owner, class Run>
    void WithOwner(ObjectHandle owner, Run&& run) noexcept {
        auto borrow = Objects().Resolve<Owner>(Access(), owner);
        Need(static_cast<bool>(borrow), "owner was not resolved");
        auto pointer = borrow.Value().Get();
        Need(static_cast<bool>(pointer), "owner was not read");
        Need(run(*pointer.Value()), "owner change failed");
    }

    template <class Owner, class Field>
    void AddRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        WithOwner<Owner>(owner, [&](Owner& value) noexcept {
            return Objects().AddReference(Access(), owner, value.*field, target).IsOk();
        });
    }

    // 스크립트 버전 하나(version, 그래프 doc)를 script에 더한다.
    ObjectHandle AddScriptVersion(ObjectHandle script, StringView name, Guid version,
                                  ScriptDoc& doc) noexcept {
        const ObjectHandle made = NewInner<PlumeScriptVersion>(script, name);
        AddRef(script, &PlumeScript::versions, made);
        doc.Canonicalize();
        PlumeScriptVersion& value = At<PlumeScriptVersion>(made);
        value.version.id = version;
        value.graph = Move(doc.document);
        return made;
    }

    // 모양대로 에셋을 만든다.
    void Build(const SystemCookShape& shape = {}) noexcept {
        // 모듈 스크립트 패키지다.
        script = NewRepresentative(SystemCookId(SystemCookScriptLow), TypeIdOf<PlumeScript>(),
                                   scriptPackage);
        ScriptDoc accel(env);
        if (shape.modulePort) {
            const ModuleShell shell = MakeModuleShell(accel);
            modulePortNode =
                PortInput(accel, SystemCookModulePortName, SystemCookPortTypeName, false);
            Guid front = shell.map;
            StringView frontPin = "Output";
            SystemCookScaleInto(accel, front, frontPin, modulePortNode, "Output", "Particles.Age");
            accel.Connect(front, frontPin, shell.output, "Source");
        } else {
            SystemAccelModule(accel, "float", "Particles.Age");
        }

        SystemCookLooseCalls(accel, shape.scriptCalls);
        SystemCookLooseReads(accel, shape.scriptReads);
        scriptVersion =
            AddScriptVersion(script, "V1", SystemCookVersion(SystemCookScriptVersionLow), accel);
        At<PlumeScript>(script).exposedVersion = SystemCookVersion(SystemCookScriptVersionLow);

        // 시스템 패키지(와 고르면 이미터 패키지)다.
        systemId = SystemCookId(shape.systemLow);
        system = NewRepresentative(systemId, TypeIdOf<PlumeSystem>(), systemPackage);
        emitter = shape.separateEmitter
                      ? NewRepresentative(SystemCookId(SystemCookEmitterLow),
                                          TypeIdOf<PlumeEmitter>(), emitterPackage)
                      : NewInner<PlumeEmitter>(system, "A");
        emitterVersion = NewInner<PlumeEmitterVersion>(emitter, "V1");
        AddRef(emitter, &PlumeEmitter::versions, emitterVersion);
        At<PlumeEmitter>(emitter).exposedVersion = SystemCookVersion(SystemCookEmitterVersionLow);
        At<PlumeEmitterVersion>(emitterVersion).version.id =
            SystemCookVersion(SystemCookEmitterVersionLow);

        SystemEmitterDoc emitterDoc(env);
        if (shape.writeMeshLod) {
            Guid front;
            StringView frontPin;
            emitterDoc.Front(emitterDoc.emitterSpawn, front, frontPin);
            const Guid set = emitterDoc.doc.MapSet({{SystemCookMeshLodName, "int", true}});
            emitterDoc.doc.SetValue(set, SystemCookMeshLodName, IntBytes({shape.meshLod}));
            emitterDoc.doc.Connect(front, frontPin, set, "Source");
            emitterDoc.doc.Connect(set, "Dest", emitterDoc.emitterSpawn, "Source");
        } else if (shape.writeShow) {
            Guid front;
            StringView frontPin;
            emitterDoc.Front(emitterDoc.emitterSpawn, front, frontPin);
            const Guid set = emitterDoc.doc.MapSet({{SystemCookShowName, "bool", true}});
            emitterDoc.doc.SetValue(set, SystemCookShowName, IntBytes({shape.showValue ? 1 : 0}));
            emitterDoc.doc.Connect(front, frontPin, set, "Source");
            emitterDoc.doc.Connect(set, "Dest", emitterDoc.emitterSpawn, "Source");
        } else {
            emitterDoc.Pass(emitterDoc.emitterSpawn);
        }

        if (shape.spawnCount > 0) {
            Guid front;
            StringView frontPin;
            emitterDoc.Front(emitterDoc.emitterUpdate, front, frontPin);
            if (shape.userDebugDraw) {
                DebugDrawCall(emitterDoc.doc, emitterDoc.map, front, frontPin);
            }

            if (shape.channelSpawn != SystemCookChannelSpawn::None) {
                ChannelSpawnCalls(emitterDoc.doc, emitterDoc.map, front, frontPin, shape);
            }

            if (shape.userPort && shape.userArrayPort && shape.userArrayEmitterAdd) {
                const Guid get =
                    emitterDoc.doc.MapGet({{SystemCookUserPortName, shape.userArrayType}});
                emitterDoc.doc.Connect(emitterDoc.map, "Output", get, "Source");
                const Guid add =
                    PortCall(emitterDoc.doc, SystemCookPortType(shape.userArrayType), "Add");
                emitterDoc.doc.Connect(get, SystemCookUserPortName, add, SystemCookArrayMemberPin);
                emitterDoc.doc.Connect(front, frontPin, add, "Source");
                front = add;
                frontPin = "Dest";
            }

            const Guid info = emitterDoc.doc.MapSet({{"Emitter.Info", PlumeSpawnInfoTypeName}});
            emitterDoc.doc.SetValue(info, "Emitter.Info",
                                    SystemCookSpawnInfoBytes(shape.spawnCount));
            emitterDoc.doc.Connect(front, frontPin, info, "Source");
            emitterDoc.doc.Connect(info, "Dest", emitterDoc.emitterUpdate, "Source");
        } else if (shape.channelSpawn != SystemCookChannelSpawn::None) {
            Guid front;
            StringView frontPin;
            emitterDoc.Front(emitterDoc.emitterUpdate, front, frontPin);
            ChannelSpawnCalls(emitterDoc.doc, emitterDoc.map, front, frontPin, shape);
            emitterDoc.doc.Connect(front, frontPin, emitterDoc.emitterUpdate, "Source");
        } else {
            emitterDoc.Pass(emitterDoc.emitterUpdate);
        }

        if (shape.callScript) {
            const Guid call = SystemCookCall(emitterDoc.doc, SystemCookId(SystemCookScriptLow),
                                             shape.callVersion);
            emitterDoc.doc.Connect(emitterDoc.map, "Output", call, "Source");
            emitterDoc.doc.Connect(call, "Dest", emitterDoc.particleSpawn, "Source");
        } else if (shape.collisionSpawnCall) {
            Need(shape.userCollisionQuery, "collision spawn call needs the collision shape");
            Guid front = emitterDoc.map;
            StringView frontPin = "Output";
            CollisionSpawnCall(emitterDoc.doc, emitterDoc.map, front, frontPin);
            emitterDoc.doc.Connect(front, frontPin, emitterDoc.particleSpawn, "Source");
        } else if (shape.channelSpawn != SystemCookChannelSpawn::None) {
            Guid front = emitterDoc.map;
            StringView frontPin = "Output";
            ChannelSpawnDataCall(emitterDoc.doc, emitterDoc.map, front, frontPin);
            emitterDoc.doc.Connect(front, frontPin, emitterDoc.particleSpawn, "Source");
        } else {
            emitterDoc.Pass(emitterDoc.particleSpawn);
        }

        emitterMapNode = emitterDoc.map;
        particleUpdateNode = emitterDoc.particleUpdate;
        if (shape.emitterPort || shape.userPort || shape.userCurvePort || shape.rendererInfoPort ||
            shape.userExportPort || shape.userStaticMesh || shape.userSkeletalMesh ||
            shape.userCollisionQuery || shape.userChannelWrite || shape.userChannelRead ||
            shape.particleRead == SystemCookParticleRead::OtherInA ||
            !shape.collectionRead.IsEmpty()) {
            Guid front = emitterDoc.map;
            StringView frontPin = "Output";
            if (!shape.collectionRead.IsEmpty()) {
                const Guid get = emitterDoc.doc.MapGet({{shape.collectionRead, "float"}});
                const Guid set = emitterDoc.doc.MapSet({{"Particles.Collected", "float"}});
                emitterDoc.doc.Connect(emitterDoc.map, "Output", get, "Source");
                emitterDoc.doc.Connect(get, shape.collectionRead, set, "Particles.Collected");
                emitterDoc.doc.Connect(front, frontPin, set, "Source");
                front = set;
                frontPin = "Dest";
            }

            if (shape.emitterPort) {
                emitterPortNode = PortInput(emitterDoc.doc, SystemCookEmitterPortName);
                emitterBareNode = PortInput(emitterDoc.doc, SystemCookEmitterBareName);
                emitterUnusedNode = PortInput(emitterDoc.doc, SystemCookEmitterUnusedName);
                SystemCookScaleInto(emitterDoc.doc, front, frontPin, emitterPortNode, "Output",
                                    "Particles.PortA");
                SystemCookScaleInto(emitterDoc.doc, front, frontPin, emitterBareNode, "Output",
                                    "Particles.PortB");
            }

            if (shape.userPort && shape.userTickPort) {
                const Guid get =
                    emitterDoc.doc.MapGet({{SystemCookUserPortName, SystemCookTickPortTypeName}});
                emitterDoc.doc.Connect(emitterDoc.map, "Output", get, "Source");
                const Guid call =
                    PortCall(emitterDoc.doc, PlumeEnsureFixturePorts().tick, "InitCount");
                const Guid set = emitterDoc.doc.MapSet({{"Particles.PortUser", "float"}});
                emitterDoc.doc.Connect(get, SystemCookUserPortName, call, "Tick");
                emitterDoc.doc.Connect(call, "result", set, "Particles.PortUser");
                emitterDoc.doc.Connect(front, frontPin, set, "Source");
                front = set;
                frontPin = "Dest";
            } else if (shape.userPort && shape.userArrayPort) {
                const Guid get =
                    emitterDoc.doc.MapGet({{SystemCookUserPortName, shape.userArrayType}});
                emitterDoc.doc.Connect(emitterDoc.map, "Output", get, "Source");
                const PlumeTypeId arrayType = SystemCookPortType(shape.userArrayType);
                const Guid value = PortCall(emitterDoc.doc, arrayType, "Get");
                const Guid length = PortCall(emitterDoc.doc, arrayType, "Length");
                const Guid set =
                    emitterDoc.doc.MapSet({{"Particles.PortUser", shape.userArrayValue},
                                           {"Particles.PortLength", "int"}});
                emitterDoc.doc.Connect(get, SystemCookUserPortName, value,
                                       SystemCookArrayMemberPin);
                emitterDoc.doc.Connect(get, SystemCookUserPortName, length,
                                       SystemCookArrayMemberPin);
                emitterDoc.doc.Connect(value, "Value", set, "Particles.PortUser");
                emitterDoc.doc.Connect(length, "Num", set, "Particles.PortLength");
                emitterDoc.doc.Connect(front, frontPin, set, "Source");
                front = set;
                frontPin = "Dest";
            } else if (shape.userPort) {
                const Guid get =
                    emitterDoc.doc.MapGet({{SystemCookUserPortName, SystemCookPortTypeName}});
                emitterDoc.doc.Connect(emitterDoc.map, "Output", get, "Source");
                SystemCookScaleInto(emitterDoc.doc, front, frontPin, get, SystemCookUserPortName,
                                    "Particles.PortUser");
            }

            if (shape.userCurvePort) {
                const Guid get =
                    emitterDoc.doc.MapGet({{SystemCookCurveUserName, SystemCookCurvePortTypeName}});
                emitterDoc.doc.Connect(emitterDoc.map, "Output", get, "Source");
                const Guid sample = PortCall(
                    emitterDoc.doc, SystemCookPortType(SystemCookCurvePortTypeName), "SampleCurve");
                const Guid set = emitterDoc.doc.MapSet({{"Particles.PortCurve", "float"}});
                emitterDoc.doc.Connect(get, SystemCookCurveUserName, sample,
                                       SystemCookCurveMemberPin);
                emitterDoc.doc.Connect(sample, "Value", set, "Particles.PortCurve");
                emitterDoc.doc.Connect(front, frontPin, set, "Source");
                front = set;
                frontPin = "Dest";
            }

            if (shape.rendererInfoPort) {
                RendererInfoReads(emitterDoc.doc, front, frontPin);
            }

            if (shape.userExportPort) {
                ExportCall(emitterDoc.doc, emitterDoc.map, front, frontPin);
            }

            if (shape.userStaticMesh) {
                StaticMeshReads(emitterDoc.doc, emitterDoc.map, front, frontPin);
            }

            if (shape.secondUserStaticMesh) {
                SecondStaticMeshRead(emitterDoc.doc, emitterDoc.map, front, frontPin);
            }

            if (shape.userSkeletalMesh) {
                SkeletalMeshReads(emitterDoc.doc, emitterDoc.map, front, frontPin);
            }

            if (shape.userCollisionQuery) {
                CollisionQueryReads(emitterDoc.doc, emitterDoc.map, front, frontPin,
                                    shape.collisionSecondCall);
            }

            if (shape.userChannelWrite) {
                ChannelWriteCall(emitterDoc.doc, emitterDoc.map, front, frontPin,
                                 shape.channelMissingPin);
            }

            if (shape.userChannelRead) {
                ChannelReadCalls(emitterDoc.doc, emitterDoc.map, front, frontPin);
            }

            if (shape.particleRead == SystemCookParticleRead::OtherInA) {
                emitterReadNode = ParticleReadCall(emitterDoc.doc, SystemCookReadEmitterName,
                                                   SystemCookReadNumName, front, frontPin);
                Preserve(emitterVersion, SystemCookReadNumName);
            }

            emitterDoc.doc.Connect(front, frontPin, emitterDoc.particleUpdate, "Source");
        } else {
            emitterDoc.Pass(emitterDoc.particleUpdate);
        }

        if (shape.stagePort) {
            Need(!shape.emitterPort, "the stage port shape replaces the emitter port shape");
            PlumeSimulationStage stage(env.allocator);
            stage.id = Guid{SystemCookStageHigh, SystemCookStageLow};
            stage.name = env.Intern(SystemCookStageName);
            const Guid output =
                emitterDoc.doc.Output(PlumeScriptRole::ParticleSimulationStage, stage.id);
            Guid front;
            StringView frontPin;
            emitterDoc.Front(output, front, frontPin);
            stagePortNode = PortInput(emitterDoc.doc, SystemCookEmitterPortName);
            SystemCookScaleInto(emitterDoc.doc, front, frontPin, stagePortNode, "Output",
                                "Particles.PortA");
            emitterDoc.doc.Connect(front, frontPin, output, "Source");
            PlumeEmitterVersion& version = At<PlumeEmitterVersion>(emitterVersion);
            version.simTarget = PlumeSimTarget::Gpu;
            Need(version.simStages.TryPushBack(Move(stage)).IsOk(), "stage was not added");
        }

        SystemCookLooseReads(emitterDoc.doc, shape.emitterReads);
        emitterDoc.doc.Canonicalize();
        At<PlumeEmitterVersion>(emitterVersion).graph = Move(emitterDoc.doc.document);

        if (!shape.inlineCalls.IsEmpty() || !shape.inlineReads.IsEmpty()) {
            const ObjectHandle inlineScript = NewInner<PlumeScript>(emitterVersion, "Inline");
            AddRef(emitterVersion, &PlumeEmitterVersion::inlineScripts, inlineScript);
            ScriptDoc inlineDoc(env);
            SystemCookLooseCalls(inlineDoc, shape.inlineCalls);
            SystemCookLooseReads(inlineDoc, shape.inlineReads);
            (void)AddScriptVersion(inlineScript, "V1",
                                   SystemCookVersion(SystemCookInlineVersionLow), inlineDoc);
        }

        if (shape.particleRead == SystemCookParticleRead::SystemSpawn ||
            shape.particleRead == SystemCookParticleRead::SystemUpdate) {
            Need(shape.secondEmitter && !shape.systemPort && shape.systemCalls.IsEmpty(),
                 "particle read system shape needs the second emitter only");
            BuildReadSystemGraph(shape.particleRead == SystemCookParticleRead::SystemSpawn);
        } else {
            // 이미터가 여럿이면 slot마다 EmitterRef가 있어야 한다(EmitterRefMissing).
            constexpr usize OneEmitter = 1;
            constexpr usize TwoEmitters = 2;
            SystemDoc systemDoc(env, shape.writeSystemState, StringView(), {}, shape.systemPort,
                                shape.secondEmitter ? TwoEmitters : OneEmitter);
            if (shape.systemPort) {
                systemPortNode = PortInput(systemDoc.doc, SystemCookSystemPortName);
                Guid front = systemDoc.updateMap;
                StringView frontPin = "Output";
                SystemCookScaleInto(systemDoc.doc, front, frontPin, systemPortNode, "Output",
                                    "System.F0");
                systemDoc.CloseUpdate(front, frontPin);
            }

            SystemCookLooseCalls(systemDoc.doc, shape.systemCalls);
            SystemCookLooseReads(systemDoc.doc, shape.systemReads);
            systemDoc.doc.Canonicalize();
            At<PlumeSystem>(system).graph = Move(systemDoc.doc.document);
        }

        WithOwner<PlumeSystem>(system, [&](PlumeSystem& value) noexcept {
            auto added = Objects().AddElement(Access(), system, value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.id = StageEmitterId(0);
            slot.name = env.Intern(SystemEmitterA);
            slot.emitterVersion = shape.slotVersion;
            if (shape.emptySlot) {
                return true;
            }

            return Objects()
                .SetElementReference(Access(), system, value.emitters, added.Value(), slot.emitter,
                                     emitter)
                .IsOk();
        });
        Need(shape.particleRead == SystemCookParticleRead::None || shape.secondEmitter,
             "particle read shape needs the second emitter");
        if (shape.secondEmitter) {
            AddSecondEmitter(shape.particleRead);
        }
        if (shape.objectUsers) {
            AddObjectUser(SystemCookObjectThingName, PlumeTypes::Object);
            AddObjectUser(SystemCookObjectMeshName, PlumeTypes::StaticMesh);
        }

        if (shape.userPort) {
            const PlumeTypeId type = shape.userArrayPort  ? SystemCookPortType(shape.userArrayType)
                                     : shape.userTickPort ? PlumeEnsureFixturePorts().tick
                                                          : PlumeEnsureFixturePorts().port;
            AddObjectUser(SystemCookUserPortName, type);
        }

        if (shape.userCurvePort) {
            AddObjectUser(SystemCookCurveUserName, SystemCookPortType(SystemCookCurvePortTypeName));
        }

        if (shape.userArrayUnused) {
            AddObjectUser(SystemCookUnusedArrayName, SystemCookPortType(shape.userArrayType));
        }

        if (shape.userExportPort) {
            AddObjectUser(SystemCookExportUserName, SystemCookPortType(SystemCookExportTypeName));
            AddObjectUser(SystemCookExportHandlerName, PlumeTypes::Object);
        }

        if (shape.userDebugDraw) {
            Need(shape.spawnCount > 0, "debug draw shape needs a spawning emitter");
            AddObjectUser(SystemCookDebugDrawUserName,
                          SystemCookPortType(SystemCookDebugDrawTypeName));
        }

        if (shape.userStaticMesh) {
            Need(shape.spawnCount > 0, "static mesh shape needs a spawning emitter");
            AddObjectUser(SystemCookStaticMeshUserName,
                          SystemCookPortType(SystemCookStaticMeshTypeName));
        }

        if (shape.secondUserStaticMesh) {
            Need(shape.userStaticMesh, "second static mesh user needs the first");
            AddObjectUser(SystemCookStaticMeshSecondUserName,
                          SystemCookPortType(SystemCookStaticMeshTypeName));
        }

        if (shape.userSkeletalMesh) {
            Need(shape.spawnCount > 0, "skeletal mesh shape needs a spawning emitter");
            AddObjectUser(SystemCookSkeletalMeshUserName,
                          SystemCookPortType(SystemCookSkeletalMeshTypeName));
        }

        if (shape.userCollisionQuery) {
            Need(shape.spawnCount > 0, "collision query shape needs a spawning emitter");
            AddObjectUser(SystemCookCollisionUserName,
                          SystemCookPortType(SystemCookCollisionTypeName));
        }

        if (shape.userChannelWrite) {
            Need(shape.spawnCount > 0, "channel write shape needs a spawning emitter");
            AddObjectUser(SystemCookChannelWriteUserName,
                          SystemCookPortType(SystemCookChannelWriteTypeName));
        }

        if (shape.userChannelRead) {
            Need(shape.spawnCount > 0, "channel read shape needs a spawning emitter");
            AddObjectUser(SystemCookChannelReadUserName,
                          SystemCookPortType(SystemCookChannelReadTypeName));
        }

        if (shape.systemPort || shape.emitterPort || shape.modulePort || shape.userPort ||
            shape.userCurvePort || shape.secondEmitter || shape.rendererInfoPort ||
            shape.userExportPort || shape.userDebugDraw || shape.userStaticMesh ||
            shape.userSkeletalMesh || shape.userCollisionQuery || shape.userChannelWrite ||
            shape.userChannelRead || !shape.collectionRead.IsEmpty()) {
            At<PlumeSystem>(system).cookOptions.trimAttributesOnCook =
                shape.particleRead != SystemCookParticleRead::None;
        }
    }

    // User.EX(map에서 읽음)의 ExportParticleData 호출을 front 사슬 끝에 잇는다
    // (SystemCookShape::userExportPort).
    void ExportCall(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin) noexcept {
        const Guid get = doc.MapGet({{SystemCookExportUserName, SystemCookExportTypeName}});
        doc.Connect(map, "Output", get, "Source");
        const Guid call =
            PortCall(doc, SystemCookPortType(SystemCookExportTypeName), "ExportParticleData");
        doc.Connect(get, SystemCookExportUserName, call, SystemCookExportMemberPin);
        doc.Connect(front, frontPin, call, "Source");
        doc.SetValue(call, "Store Data", IntBytes({SystemCookExportStore}));
        doc.SetValue(call, "Position",
                     FloatBytes({SystemCookExportPosition[0], SystemCookExportPosition[1],
                                 SystemCookExportPosition[2]}));
        doc.SetValue(call, "Size", FloatBytes({SystemCookExportSize}));
        doc.SetValue(call, "Velocity",
                     FloatBytes({SystemCookExportVelocity[0], SystemCookExportVelocity[1],
                                 SystemCookExportVelocity[2]}));
        front = call;
        frontPin = "Dest";
    }

    // User.SM(map에서 읽음)의 읽기를 front 사슬 끝에 잇는다(SystemCookShape::userStaticMesh):
    // GetVertexCount → MeshCount, RandomTriangle → GetTriangleWS의 Position → MeshPos.
    void StaticMeshReads(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin) noexcept {
        const PlumeTypeId type = SystemCookPortType(SystemCookStaticMeshTypeName);
        const Guid get = doc.MapGet({{SystemCookStaticMeshUserName, SystemCookStaticMeshTypeName}});
        doc.Connect(map, "Output", get, "Source");
        const Guid count = PortCall(doc, type, "GetVertexCount");
        const Guid random = PortCall(doc, type, "RandomTriangle");
        const Guid surface = PortCall(doc, type, "GetTriangleWS");
        for (const Guid call : {count, random, surface}) {
            doc.Connect(get, SystemCookStaticMeshUserName, call, SystemCookStaticMeshMemberPin);
        }

        doc.SetValue(random, "RandomInfo", IntBytes({0, 0, SystemCookStaticMeshSeed3}));
        doc.Connect(random, "Triangle", surface, "Triangle");
        doc.Connect(random, "BaryCoord", surface, "BaryCoord");
        const Guid set = doc.MapSet(
            {{SystemCookMeshCountName, "int"}, {SystemCookMeshPositionName, "position"}});
        doc.Connect(count, "Count", set, SystemCookMeshCountName);
        doc.Connect(surface, "Position", set, SystemCookMeshPositionName);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // User.SK(map에서 읽음)의 읽기를 front 사슬 끝에 잇는다(SystemCookShape::userSkeletalMesh):
    // GetVertexCount → MeshCount, RandomTriCoord → GetSkinnedTriangleDataWS의 Position → MeshPos,
    // GetSkinnedBoneDataWS(뼈 SystemCookSkeletalMeshBone)의 Position → BonePos.
    void SkeletalMeshReads(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin) noexcept {
        const PlumeTypeId type = SystemCookPortType(SystemCookSkeletalMeshTypeName);
        const Guid get =
            doc.MapGet({{SystemCookSkeletalMeshUserName, SystemCookSkeletalMeshTypeName}});
        doc.Connect(map, "Output", get, "Source");
        const Guid count = PortCall(doc, type, "GetVertexCount");
        const Guid random = PortCall(doc, type, "RandomTriCoord");
        const Guid surface = PortCall(doc, type, "GetSkinnedTriangleDataWS");
        const Guid bone = PortCall(doc, type, "GetSkinnedBoneDataWS");
        for (const Guid call : {count, random, surface, bone}) {
            doc.Connect(get, SystemCookSkeletalMeshUserName, call, SystemCookSkeletalMeshMemberPin);
        }

        doc.SetValue(random, "RandomInfo", IntBytes({0, 0, SystemCookStaticMeshSeed3}));
        doc.Connect(random, "Coord", surface, "Coord");
        doc.SetValue(bone, "Bone", IntBytes({SystemCookSkeletalMeshBone}));
        const Guid set = doc.MapSet({{SystemCookMeshCountName, "int"},
                                     {SystemCookMeshPositionName, "position"},
                                     {SystemCookBonePositionName, "position"}});
        doc.Connect(count, "Count", set, SystemCookMeshCountName);
        doc.Connect(surface, "Position", set, SystemCookMeshPositionName);
        doc.Connect(bone, "Position", set, SystemCookBonePositionName);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // CollisionQuery 호출 call의 멤버 핀(get의 User.Col)과 상수 입력(시작·끝·채널)을 둔다.
    void CollisionQueryInputs(ScriptDoc& doc, Guid get, Guid call) noexcept {
        doc.Connect(get, SystemCookCollisionUserName, call, SystemCookCollisionMemberPin);
        doc.SetValue(call, "TraceStartWorld",
                     FloatBytes({SystemCookCollisionStart[0], SystemCookCollisionStart[1],
                                 SystemCookCollisionStart[2]}));
        doc.SetValue(call, "TraceEndWorld",
                     FloatBytes({SystemCookCollisionEnd[0], SystemCookCollisionEnd[1],
                                 SystemCookCollisionEnd[2]}));
        doc.SetValue(call, "TraceChannel", IntBytes({SystemCookCollisionChannel}));
    }

    // User.Col의 동기·비동기 질의를 front 사슬 끝에 잇는다(SystemCookShape::userCollisionQuery).
    // second면 둘째 비동기 호출(Particles.QueryId2)을 더한다.
    void CollisionQueryReads(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin,
                             bool second) noexcept {
        const PlumeTypeId type = SystemCookPortType(SystemCookCollisionTypeName);
        const Guid get = doc.MapGet({{SystemCookCollisionUserName, SystemCookCollisionTypeName},
                                     {SystemCookQueryIdName, "int"}});
        doc.Connect(map, "Output", get, "Source");
        const Guid sync = PortCall(doc, type, "PerformCollisionQuerySyncCPU");
        const Guid async = PortCall(doc, type, "PerformCollisionQueryAsyncCPU");
        CollisionQueryInputs(doc, get, sync);
        CollisionQueryInputs(doc, get, async);
        doc.Connect(get, SystemCookQueryIdName, async, "PreviousFrameQueryID");
        const Guid set = doc.MapSet({{SystemCookSyncValidName, "bool"},
                                     {SystemCookSyncPositionName, "position"},
                                     {SystemCookQueryIdName, "int"},
                                     {SystemCookAsyncValidName, "bool"},
                                     {SystemCookAsyncPositionName, "position"},
                                     {SystemCookAsyncFrictionName, "float"}});
        doc.Connect(sync, "CollisionValid", set, SystemCookSyncValidName);
        doc.Connect(sync, "CollisionPosWorld", set, SystemCookSyncPositionName);
        doc.Connect(async, "NextFrameQueryID", set, SystemCookQueryIdName);
        doc.Connect(async, "CollisionValid", set, SystemCookAsyncValidName);
        doc.Connect(async, "CollisionPosWorld", set, SystemCookAsyncPositionName);
        doc.Connect(async, "CollisionMaterialFriction", set, SystemCookAsyncFrictionName);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
        if (!second) {
            return;
        }

        const Guid secondGet =
            doc.MapGet({{SystemCookCollisionUserName, SystemCookCollisionTypeName},
                        {SystemCookSecondQueryIdName, "int"}});
        doc.Connect(map, "Output", secondGet, "Source");
        const Guid secondAsync = PortCall(doc, type, "PerformCollisionQueryAsyncCPU");
        CollisionQueryInputs(doc, secondGet, secondAsync);
        doc.Connect(secondGet, SystemCookSecondQueryIdName, secondAsync, "PreviousFrameQueryID");
        const Guid secondSet = doc.MapSet({{SystemCookSecondQueryIdName, "int"}});
        doc.Connect(secondAsync, "NextFrameQueryID", secondSet, SystemCookSecondQueryIdName);
        doc.Connect(front, frontPin, secondSet, "Source");
        front = secondSet;
        frontPin = "Dest";
    }

    // User.CW의 Append를 front 사슬 끝에 잇는다(SystemCookShape::userChannelWrite): 가변 입력
    // Value·Where·Count(missing이면 Missing도) → Success를 Particles.WriteOk에.
    void ChannelWriteCall(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin,
                          bool missing) noexcept {
        const PlumeTypeId type = SystemCookPortType(SystemCookChannelWriteTypeName);
        const Guid get =
            doc.MapGet({{SystemCookChannelWriteUserName, SystemCookChannelWriteTypeName},
                        {"Particles.Position", "position"}});
        doc.Connect(map, "Output", get, "Source");
        const Guid call =
            missing
                ? PortCallVariadic(doc, type, "Append",
                                   {{"Value", "float"},
                                    {"Where", "position"},
                                    {"Count", "int"},
                                    {"Missing", "float"}},
                                   {})
                : PortCallVariadic(doc, type, "Append",
                                   {{"Value", "float"}, {"Where", "position"}, {"Count", "int"}},
                                   {});
        doc.Connect(get, SystemCookChannelWriteUserName, call, SystemCookChannelWriteMemberPin);
        doc.Connect(get, "Particles.Position", call, "Where");
        doc.SetValue(call, "Value", FloatBytes({SystemCookChannelValue}));
        doc.SetValue(call, "Count", IntBytes({SystemCookChannelCount}));
        if (missing) {
            doc.SetValue(call, "Missing", FloatBytes({1.0f}));
        }

        doc.Connect(front, frontPin, call, "Source");
        const Guid set = doc.MapSet({{SystemCookWriteOkName, "bool"}});
        doc.Connect(call, "Success", set, SystemCookWriteOkName);
        doc.Connect(call, "Dest", set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // User.CR의 생성 호출을 front 사슬 끝에 잇는다(SystemCookShape::channelSpawn — 이미터 갱신).
    void ChannelSpawnCalls(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin,
                           const SystemCookShape& shape) noexcept {
        Need(shape.userChannelRead, "channel spawn calls need the channel read user");
        const PlumeTypeId type = SystemCookPortType(SystemCookChannelReadTypeName);
        const Guid get = doc.MapGet({{SystemCookChannelReadUserName, SystemCookChannelReadTypeName},
                                     {"Engine.Emitter.ID", PlumeEmitterIdTypeName}});
        doc.Connect(map, "Output", get, "Source");
        auto chain = [&](Guid call) noexcept {
            doc.Connect(get, SystemCookChannelReadUserName, call, SystemCookChannelReadMemberPin);
            doc.Connect(get, "Engine.Emitter.ID", call, "Emitter ID");
            doc.SetValue(call, "Enable", IntBytes({shape.channelSpawnEnable ? 1 : 0}));
            doc.Connect(front, frontPin, call, "Source");
            front = call;
            frontPin = "Dest";
        };
        // ClampMin 0·ClampMax −1(상한 없음)·난수 배율 1이다.
        auto direct = [&](StringView name, StringView varType) noexcept {
            const Guid call =
                PortCall(doc, type, "SpawnDirect", {{"VarName", name}, {"VarType", varType}});
            doc.SetValue(call, "Mode", IntBytes({shape.channelSpawnMode}));
            doc.SetValue(call, "ClampMax", IntBytes({-1}));
            chain(call);
        };
        switch (shape.channelSpawn) {
        case SystemCookChannelSpawn::None:
            return;
        case SystemCookChannelSpawn::Conditional: {
            const Guid call = shape.channelSpawnCondition
                                  ? PortCallVariadic(doc, type, "SpawnConditional",
                                                     {{"Value", "float"}}, {})
                                  : PortCall(doc, type, "SpawnConditional");
            doc.SetValue(call, "Mode", IntBytes({shape.channelSpawnMode}));
            doc.SetValue(call, "Operator", IntBytes({shape.channelSpawnOperator}));
            doc.SetValue(call, "Min Spawn Count", IntBytes({shape.channelSpawnMin}));
            doc.SetValue(call, "Max Spawn Count", IntBytes({shape.channelSpawnMax}));
            if (shape.channelSpawnCondition) {
                doc.SetValue(call, "Value", FloatBytes({shape.channelConditionValue}));
            }

            chain(call);
            return;
        }
        case SystemCookChannelSpawn::Direct:
            direct("Count", "int");
            return;
        case SystemCookChannelSpawn::ScaleThenDirect: {
            const Guid scale =
                PortCall(doc, type, "ScaleSpawnCount", {{"VarName", "Value"}, {"VarType", "float"}});
            doc.SetValue(scale, "Mode", IntBytes({shape.channelScaleMode}));
            doc.SetValue(scale, "ClampMax", FloatBytes({-1.0f}));
            chain(scale);
            direct("Count", "int");
            return;
        }
        case SystemCookChannelSpawn::DirectBadVar:
            direct("Value", "float");
            return;
        }
    }

    // 입자 생성의 GetNDCSpawnData를 front 사슬 끝에 잇는다(SystemCookShape::channelSpawn).
    void ChannelSpawnDataCall(ScriptDoc& doc, Guid map, Guid& front,
                              StringView& frontPin) noexcept {
        const PlumeTypeId type = SystemCookPortType(SystemCookChannelReadTypeName);
        const Guid get = doc.MapGet({{SystemCookChannelReadUserName, SystemCookChannelReadTypeName},
                                     {"Engine.Emitter.ID", PlumeEmitterIdTypeName},
                                     {"Engine.ExecIndex", "int"}});
        doc.Connect(map, "Output", get, "Source");
        const Guid call = PortCall(doc, type, "GetNDCSpawnData");
        doc.Connect(get, SystemCookChannelReadUserName, call, SystemCookChannelReadMemberPin);
        doc.Connect(get, "Engine.Emitter.ID", call, "Emitter ID");
        doc.Connect(get, "Engine.ExecIndex", call, "Spawned Particle Exec Index");
        const Guid set = doc.MapSet({{SystemCookNdcIndexName, "int"},
                                     {SystemCookNdcSpawnIndexName, "int"},
                                     {SystemCookNdcSpawnCountName, "int"}});
        doc.Connect(call, "NDC Index", set, SystemCookNdcIndexName);
        doc.Connect(call, "NDC Spawn Index", set, SystemCookNdcSpawnIndexName);
        doc.Connect(call, "NDC Spawn Count", set, SystemCookNdcSpawnCountName);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // User.CR의 Num·Read·Consume을 front 사슬 끝에 잇는다(SystemCookShape::userChannelRead).
    void ChannelReadCalls(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin) noexcept {
        const PlumeTypeId type = SystemCookPortType(SystemCookChannelReadTypeName);
        const Guid get =
            doc.MapGet({{SystemCookChannelReadUserName, SystemCookChannelReadTypeName}});
        doc.Connect(map, "Output", get, "Source");
        const Guid num = PortCall(doc, type, "Num");
        const Guid read =
            PortCallVariadic(doc, type, "Read", {}, {{"Value", "float"}, {"Where", "position"}});
        const Guid consume = PortCallVariadic(doc, type, "Consume", {}, {{"Count", "int"}});
        for (const Guid call : {num, read, consume}) {
            doc.Connect(get, SystemCookChannelReadUserName, call, SystemCookChannelReadMemberPin);
        }

        const Guid set = doc.MapSet({{SystemCookChannelNumName, "int"},
                                     {SystemCookReadOkName, "bool"},
                                     {SystemCookReadValueName, "float"},
                                     {SystemCookReadWhereName, "position"},
                                     {SystemCookConsumeIndexName, "int"},
                                     {SystemCookConsumeCountName, "int"}});
        doc.Connect(num, "Num", set, SystemCookChannelNumName);
        doc.Connect(read, "Success", set, SystemCookReadOkName);
        doc.Connect(read, "Value", set, SystemCookReadValueName);
        doc.Connect(read, "Where", set, SystemCookReadWhereName);
        doc.Connect(consume, "Index", set, SystemCookConsumeIndexName);
        doc.Connect(consume, "Count", set, SystemCookConsumeCountName);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // 입자 생성 스크립트의 비동기 질의(지난 번호 0)를 front 사슬 끝에 잇는다
    // (SystemCookShape::collisionSpawnCall).
    void CollisionSpawnCall(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin) noexcept {
        const Guid get = doc.MapGet({{SystemCookCollisionUserName, SystemCookCollisionTypeName}});
        doc.Connect(map, "Output", get, "Source");
        const Guid async = PortCall(doc, SystemCookPortType(SystemCookCollisionTypeName),
                                    "PerformCollisionQueryAsyncCPU");
        CollisionQueryInputs(doc, get, async);
        const Guid set = doc.MapSet({{SystemCookSpawnQueryIdName, "int"}});
        doc.Connect(async, "NextFrameQueryID", set, SystemCookSpawnQueryIdName);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // User.SM2(map에서 읽음)의 GetVertexCount를 Particles.MeshCount2에 쓰는 읽기를 front 사슬 끝에
    // 잇는다(SystemCookShape::secondUserStaticMesh).
    void SecondStaticMeshRead(ScriptDoc& doc, Guid map, Guid& front,
                              StringView& frontPin) noexcept {
        const Guid get =
            doc.MapGet({{SystemCookStaticMeshSecondUserName, SystemCookStaticMeshTypeName}});
        doc.Connect(map, "Output", get, "Source");
        const Guid count =
            PortCall(doc, SystemCookPortType(SystemCookStaticMeshTypeName), "GetVertexCount");
        doc.Connect(get, SystemCookStaticMeshSecondUserName, count, SystemCookStaticMeshMemberPin);
        const Guid set = doc.MapSet({{SystemCookMeshSecondCountName, "int"}});
        doc.Connect(count, "Count", set, SystemCookMeshSecondCountName);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // User.Draw(map에서 읽음)의 DrawLinePersistent 호출을 front 사슬 끝에 잇는다
    // (SystemCookShape::userDebugDraw). 좌표 공간 입력은 기본값(Local)이다.
    void DebugDrawCall(ScriptDoc& doc, Guid map, Guid& front, StringView& frontPin) noexcept {
        const Guid get = doc.MapGet({{SystemCookDebugDrawUserName, SystemCookDebugDrawTypeName}});
        doc.Connect(map, "Output", get, "Source");
        const Guid call =
            PortCall(doc, SystemCookPortType(SystemCookDebugDrawTypeName),
                     SystemCookDebugDrawFunction, {{"Identifier", SystemCookDebugDrawIdentifier}});
        doc.Connect(get, SystemCookDebugDrawUserName, call, SystemCookDebugDrawMemberPin);
        doc.Connect(front, frontPin, call, "Source");
        doc.SetValue(call, "StartLocation",
                     FloatBytes({SystemCookDebugDrawStart[0], SystemCookDebugDrawStart[1],
                                 SystemCookDebugDrawStart[2]}));
        doc.SetValue(call, "EndLocation",
                     FloatBytes({SystemCookDebugDrawEnd[0], SystemCookDebugDrawEnd[1],
                                 SystemCookDebugDrawEnd[2]}));
        doc.SetValue(call, "Color",
                     FloatBytes({SystemCookDebugDrawColor[0], SystemCookDebugDrawColor[1],
                                 SystemCookDebugDrawColor[2], SystemCookDebugDrawColor[3]}));
        front = call;
        frontPin = "Dest";
    }

    // 렌더러 정보 포트 Input 둘의 읽기를 front 사슬 끝에 잇는다(SystemCookShape::rendererInfoPort).
    void RendererInfoReads(ScriptDoc& doc, Guid& front, StringView& frontPin) noexcept {
        spriteInfoNode = PortInput(doc, SystemCookSpriteInfoName, SystemCookSpriteInfoTypeName);
        meshInfoNode = PortInput(doc, SystemCookMeshInfoName, SystemCookMeshInfoTypeName);
        const PlumeTypeId sprite = SystemCookPortType(SystemCookSpriteInfoTypeName);
        const PlumeTypeId mesh = SystemCookPortType(SystemCookMeshInfoTypeName);
        const Guid valid = PortCall(doc, sprite, "IsValid");
        const Guid subUv = PortCall(doc, sprite, "GetSubUVDetails");
        const Guid count = PortCall(doc, mesh, "GetNumMeshes");
        const Guid bounds = PortCall(doc, mesh, "GetMeshLocalBounds");
        const Guid set = doc.MapSet({{"Particles.InfoValid", "bool"},
                                     {"Particles.InfoSubImage", "vec2"},
                                     {"Particles.InfoCount", "int"},
                                     {"Particles.InfoSize", "vec3"}});
        doc.Connect(spriteInfoNode, "Output", valid, SystemCookSpriteInfoMemberPin);
        doc.Connect(spriteInfoNode, "Output", subUv, SystemCookSpriteInfoMemberPin);
        doc.Connect(meshInfoNode, "Output", count, SystemCookMeshInfoMemberPin);
        doc.Connect(meshInfoNode, "Output", bounds, SystemCookMeshInfoMemberPin);
        doc.Connect(valid, "IsValid", set, "Particles.InfoValid");
        doc.Connect(subUv, "SubImageSize", set, "Particles.InfoSubImage");
        doc.Connect(count, "OutNumMeshes", set, "Particles.InfoCount");
        doc.Connect(bounds, "OutSize", set, "Particles.InfoSize");
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
    }

    // ParticleRead 포트 Input input의 Get Num Particles → set{target int}을 front 사슬 끝에 잇는다.
    // Input 노드 id다.
    Guid ParticleReadCall(ScriptDoc& doc, StringView input, StringView target, Guid& front,
                          StringView& frontPin) noexcept {
        const Guid port = PortInput(doc, input, SystemCookParticleReadTypeName);
        const Guid call =
            PortCall(doc, SystemCookPortType(SystemCookParticleReadTypeName), "Get Num Particles");
        const Guid set = doc.MapSet({{target, "int"}});
        doc.Connect(port, "Output", call, SystemCookParticleReadMemberPin);
        doc.Connect(call, "Num Particles", set, target);
        doc.Connect(front, frontPin, set, "Source");
        front = set;
        frontPin = "Dest";
        return port;
    }

    // 이미터 판 version의 attributesToPreserve에 name을 더한다(다듬기가 남긴다).
    void Preserve(ObjectHandle version, StringView name) noexcept {
        Need(At<PlumeEmitterVersion>(version)
                 .attributesToPreserve.TryPushBack(env.Intern(name))
                 .IsOk(),
             "preserved attribute was not added");
    }

    // 시스템 그래프를 손으로 만든다(ParticleRead 시스템 모양): 생성(System.ExecutionState 0)과
    // 갱신이 inSpawn 쪽에서 ReadSys를 읽어 System.ReadNum에 쓴 뒤 EmitterRef A·B를 지난다.
    void BuildReadSystemGraph(bool inSpawn) noexcept {
        ScriptDoc doc(env);
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState",
                     IntBytes({static_cast<int32>(PlumeExecutionState::Active)}));
        doc.Connect(spawnMap, "Output", state, "Source");
        Guid spawnFront = state;
        StringView spawnPin = "Dest";
        const Guid updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid update = doc.Output(PlumeScriptRole::SystemUpdate);
        Guid updateFront = updateMap;
        StringView updatePin = "Output";
        systemReadNode =
            ParticleReadCall(doc, SystemCookReadSystemName, SystemCookSystemReadNumName,
                             inSpawn ? spawnFront : updateFront, inSpawn ? spawnPin : updatePin);
        StageChain(doc, spawnFront, spawnPin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        StageChain(doc, updateFront, updatePin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate)},
                   update);
        doc.Canonicalize();
        At<PlumeSystem>(system).graph = Move(doc.document);
    }

    // 둘째 이미터 slot B를 더한다(SystemCookShape::secondEmitter — particleRead면 입자 생성이
    // Particles.ReadMe를 쓰고, SelfInB면 입자 갱신이 ReadB를 읽는다).
    void AddSecondEmitter(SystemCookParticleRead particleRead) noexcept {
        secondEmitter = NewInner<PlumeEmitter>(system, SystemEmitterB);
        secondEmitterVersion = NewInner<PlumeEmitterVersion>(secondEmitter, "V1");
        AddRef(secondEmitter, &PlumeEmitter::versions, secondEmitterVersion);
        At<PlumeEmitter>(secondEmitter).exposedVersion =
            SystemCookVersion(SystemCookEmitterVersionLow);
        At<PlumeEmitterVersion>(secondEmitterVersion).version.id =
            SystemCookVersion(SystemCookEmitterVersionLow);
        SystemEmitterDoc emitterDoc(env);
        emitterDoc.Pass(emitterDoc.emitterSpawn);
        emitterDoc.Pass(emitterDoc.emitterUpdate);
        if (particleRead != SystemCookParticleRead::None) {
            (void)emitterDoc.WriteFloat(emitterDoc.particleSpawn, SystemCookReadMeName,
                                        SystemCookReadMeValue);
        } else {
            emitterDoc.Pass(emitterDoc.particleSpawn);
        }

        Guid front = emitterDoc.map;
        StringView frontPin = "Output";
        secondPortNode = PortInput(emitterDoc.doc, SystemCookEmitterPortName);
        SystemCookScaleInto(emitterDoc.doc, front, frontPin, secondPortNode, "Output",
                            "Particles.PortA");
        if (particleRead == SystemCookParticleRead::SelfInB) {
            secondReadNode = ParticleReadCall(emitterDoc.doc, SystemCookReadEmitterName,
                                              SystemCookReadNumName, front, frontPin);
            Preserve(secondEmitterVersion, SystemCookReadNumName);
        }

        emitterDoc.doc.Connect(front, frontPin, emitterDoc.particleUpdate, "Source");
        emitterDoc.doc.Canonicalize();
        At<PlumeEmitterVersion>(secondEmitterVersion).graph = Move(emitterDoc.doc.document);
        WithOwner<PlumeSystem>(system, [&](PlumeSystem& value) noexcept {
            auto added = Objects().AddElement(Access(), system, value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.id = StageEmitterId(1);
            slot.name = env.Intern(SystemEmitterB);
            return Objects()
                .SetElementReference(Access(), system, value.emitters, added.Value(), slot.emitter,
                                     secondEmitter)
                .IsOk();
        });
    }

    // 객체 User 선언 하나(값 byte 없음)와 빈 객체 원소를 시스템에 더한다.
    void AddObjectUser(StringView name, PlumeTypeId type) noexcept {
        WithOwner<PlumeSystem>(system, [&](PlumeSystem& value) noexcept {
            auto added = value.userParameters.TryEmplaceBack(value.userParameters.GetAllocator());
            if (!added) {
                return false;
            }

            added.Value()->name = env.Intern(name);
            added.Value()->type = env.Intern(PlumeTypeRegistry::Name(type));
            return Objects()
                .AddReference(Access(), system, value.userParameterObjects, ObjectHandle{})
                .IsOk();
        });
    }

    // 시스템 패키지를 쿠킹한다(package가 null이 아니면 그 패키지와 id).
    Result<void> Cook(SystemCookOut& out, CookDependencyOpener* opener,
                      NuggetCache* nuggets = nullptr, bool verify = false,
                      ObjectHandle package = ObjectHandle{}, AssetId id = AssetId{}) noexcept {
        CookContext context = Context(out, opener, package, id);
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        return processor.Cook(context);
    }

    // 시스템 패키지를 다른 처리기로 쿠킹한다(로드 시험의 손상 compiled — 기본 처리기).
    Result<void> CookWith(const CookProcessor& other, SystemCookOut& out) noexcept {
        CookContext context = Context(out, nullptr, ObjectHandle{}, AssetId{});
        return other.Cook(context);
    }

    CookContext Context(SystemCookOut& out, CookDependencyOpener* opener, ObjectHandle package,
                        AssetId id) noexcept {
        entry.id = id.IsNull() ? systemId : id;
        CookContext context;
        context.dependencies = opener;
        context.allocator = &env.allocator;
        context.registry = editor.Get();
        context.access = Access();
        context.package = package.IsNull() ? systemPackage.Handle() : package;
        context.entry = &entry;
        context.profile = &profile;
        context.profileSettings = profileSettings;
        context.cookerVersion = cookerVersion;
        context.bulkSource = &bulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return context;
    }

    // 쿠킹 패키지를 쿠킹 Registry로 올려 대표 시스템을 찾는다(패키지는 loadedPackage가 쥔다).
    ObjectHandle Load(Span<const uint8> bytes) noexcept {
        Array<uint8> copy(env.allocator);
        Need(copy.TryAppend(bytes).IsOk(), "copy failed");
        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(env.allocator, env.allocator, *cooked,
                                                         env.types, cooked->OwnerAccess(), options);
        Need(made && made.Value()->Prepare(Move(copy), nullptr), "cooked package did not prepare");
        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {made.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        Need(InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) &&
                 transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)),
             "cooked package was not instantiated");
        auto pinned = cooked->TryPin<Package>(cooked->OwnerAccess(), handles[0]);
        Need(static_cast<bool>(pinned), "cooked package was not pinned");
        loadedPackage = Move(pinned.Value());
        auto child = cooked->FindChild(cooked->OwnerAccess(), handles[0], "");
        Need(static_cast<bool>(child), "cooked system is missing");
        return child.Value();
    }

    // 로드한 쿠킹 시스템의 compiled bulk byte다.
    Array<uint8> LoadedCompiled(ObjectHandle loaded) noexcept {
        auto owner = cooked->Resolve<Package>(cooked->OwnerAccess(), loadedPackage.Handle());
        auto value = cooked->Resolve<PlumeSystem>(cooked->OwnerAccess(), loaded);
        Need(owner && owner.Value().Get() && value && value.Value().Get(),
             "cooked system was not read");
        auto bytes = owner.Value().Get().Value()->BulkBytes(value.Value().Get().Value()->compiled);
        Need(static_cast<bool>(bytes), "compiled bulk was not read");
        Array<uint8> out(env.allocator);
        Need(out.TryAppend(bytes.Value()).IsOk(), "copy failed");
        return out;
    }

    ScriptEnv env;
    bool ready = false;
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> systemPackage;
    RootRef<Package> emitterPackage;
    RootRef<Package> scriptPackage;
    RootRef<Package> loadedPackage;
    AssetId systemId = SystemCookId(SystemCookSystemLow);
    ObjectHandle system{};
    ObjectHandle emitter{};
    ObjectHandle emitterVersion{};
    // 둘째 이미터 slot B의 이미터·판·포트 Input 노드다(secondEmitter 모양이 아니면 빈 값).
    ObjectHandle secondEmitter{};
    ObjectHandle secondEmitterVersion{};
    Guid secondPortNode{};
    // stagePort 모양의 포트 Input 노드 id다(고르지 않으면 빈 id).
    Guid stagePortNode{};
    // PU8f5 ParticleRead 모양의 포트 Input 노드 id다(고르지 않은 자리는 빈 id).
    Guid emitterReadNode{};
    Guid secondReadNode{};
    Guid systemReadNode{};
    ObjectHandle script{};
    ObjectHandle scriptVersion{};
    // PU8c2 포트 모양의 노드 id다(고르지 않은 모양은 빈 id). emitterMapNode·particleUpdateNode는
    // 늘 채운다(진단 시험의 NotPortType·NotInput 노드).
    Guid systemPortNode{};
    Guid emitterPortNode{};
    Guid emitterBareNode{};
    Guid emitterUnusedNode{};
    Guid modulePortNode{};
    // PU8f3 렌더러 정보 포트 Input 노드 id다(rendererInfoPort 모양이 아니면 빈 id).
    Guid spriteInfoNode{};
    Guid meshInfoNode{};
    Guid emitterMapNode{};
    Guid particleUpdateNode{};
    MemoryBulkSource bulk;
    TargetProfile profile;
    // 쿠킹 Summary 값이다(로드 시험은 매니페스트와 맞춘다).
    ContentHash profileSettings{};
    uint32 cookerVersion = SystemCookCookerVersion;
    AssetIndexEntry entry;
    PlumeSystemCookProcessor processor;
};

// 시험 포트를 catalog보다 먼저 넣은 쿠킹 장면이다(기반 클래스 차례 — PortFixtureStart가
// SystemCookScene의 ScriptEnv보다 먼저 만들어진다). 포트 모양(SystemCookShape)은 이 장면에서만
// 고른다.
struct PortCookScene : PortFixtureStart, SystemCookScene {
    PortCookScene() noexcept {
        ready = ready && RegisterPlumeTestFixturesTypes(env.modules).IsOk();
    }
};

// 시험 포트 Scale 함수 모양이다(판 1, 입력 하나, 출력 하나).
inline constexpr uint32 PortCookScaleInputs = 1;
inline constexpr uint32 PortCookScaleOutputs = 1;
// 결합하지 못한 실행 객체의 표시 값이다(어떤 시험 scale과도 다르다).
inline constexpr float PortCookNoScale = -1.0f;

// 시험 포트 실행 객체의 Scale 결합이 가리키는 scale이다(PlumeFixturePort 실행 객체는 userData가
// scale — Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.7절 시험). 결합하지
// 못하면 PortCookNoScale이다.
inline float PortCookRuntimeScale(const PlumePortRuntime& runtime) noexcept {
    PlumePortBindInfo info;
    info.function = "Scale";
    info.functionVersion = PlumeFixtureScaleVersion;
    info.inputCount = PortCookScaleInputs;
    info.outputCount = PortCookScaleOutputs;
    auto bound = runtime.Bind(info, nullptr);
    if (!bound || bound.Value().userData == nullptr) {
        return PortCookNoScale;
    }

    return *static_cast<const float*>(bound.Value().userData);
}

} // namespace rocks::plume_system_cook_test

#endif
