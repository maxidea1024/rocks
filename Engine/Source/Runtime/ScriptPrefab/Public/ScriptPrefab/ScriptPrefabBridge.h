#pragma once

#include <Base/Types.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ScriptAssetBridge;
class ScriptRuntime;

// `World.Spawn`의 schema 함수 ID다(25장 29.21절 b3-D1 — schema의 World 문맥 타입이 이 ID로
// 선언한다: `Spawn(prefab: PrefabAsset, at: Transform): Result<Actor>`, effects spawn — Sparks는
// `Result<T?>`를 받지 않는다, S0401).
inline constexpr Guid ScriptPrefabSpawnFunctionId{0x53505046ull, 0x5350415701ull};

// Sparks prefab bridge다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.21절): ScriptSession 하나의
// 확장으로 runtime에 host 정의 엔진 함수 `World.Spawn(prefab, at)`을 넣는다(ScriptRuntime
// DefineHostFunction — 29.20절).
// - 부름: 에셋 값의 lease(ScriptAssetBridge::LeaseOf)로 session이 묶인 World의
//   PrefabSubsystem PrefabWorld에 prefab을 spawn한다(지속 Level, 원점 at). spawn 범위
//   (ScriptRuntime::BeginSpawnScope) 안이라 새 Actor의 Awake·Enable은 부른 조각 안에서 중첩으로
//   돌고 반환 전에 끝난다. Start는 뒤 단계다.
// - 결과: 성공이면 실효 루트 0번 Actor다. 그 Actor가 Awake에서 자기 파괴를 요청했으면 파괴 대기
//   객체라 스크립트는 null로 읽는다(SL 4.3절·5장 — UE SpawnActor가 null을 돌려주는 자리). 실패(hook
//   구간 실패·Awake·Enable fault 포함)는 `Error.SpawnFailed`이고 원인 Warning 한 줄을 남긴다.
//   PrefabSubsystem이 없거나 AssetManager에 붙지 않았어도 `Error.SpawnFailed`다.
// - 상한: 조각 1,024·단계 8,192·중첩 16을 넘는 생성은 부른 조각의 BudgetExceeded fault다.
// - 상주: spawn한 Actor가 사는 동안 Prefab 장부가 원형 lease를 쥔다(스크립트가 prefab 값을 놓아도
//   해제되지 않는다 — SL 7장).
//
// 사용 예:
//   ScriptAssetBridge assets(&assetManager);
//   ScriptPrefabBridge prefabs(assets);
//   (void)session.AddExtension(assets.Extension());    // 에셋 bridge 먼저
//   (void)session.AddExtension(prefabs.Extension());   // session BindWorld 전에
//
// 수명: 에셋 bridge는 이 bridge보다, 이 bridge는 session보다 오래 산다. 한 bridge는 session 하나
// 전용이다(다른 session의 install은 InvalidArgument — 같은 session의 다시 묶기는 된다). 스레드:
// session·World와 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTPREFAB_API ScriptPrefabBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptPrefab";

    explicit ScriptPrefabBridge(ScriptAssetBridge& assets) noexcept;
    ScriptPrefabBridge(const ScriptPrefabBridge&) = delete;
    ScriptPrefabBridge& operator=(const ScriptPrefabBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    // install한 session이다(아직 없으면 null).
    ScriptSession* Session() const noexcept {
        return session_;
    }

    // `World.Spawn` 부름 수와 그중 `Error.SpawnFailed`로 끝난 수다(시험·진단 — 상한 fault는 세지
    // 않는다).
    uint64 SpawnCalls() const noexcept {
        return spawnCalls_;
    }

    uint64 SpawnFailures() const noexcept {
        return spawnFailures_;
    }

    // 확장 install이다(ScriptSessionInstall): `World.Spawn`을 runtime에 정의한다. 에셋 bridge가
    // 같은 session에 먼저 install되지 않았으면 DependencyFailed, 다른 session이면 InvalidArgument,
    // 정의 실패는 그 오류이고 reason에 영어 한 줄 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

private:
    // `World.Spawn` host 정의 함수(ScriptHostFunctionDesc)다.
    static Result<uint64> BindSpawn(void* context, StringView name, StringView descriptor,
                                    TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallSpawn(void* context, uint64 value,
                                         sparks::VmHostCall& call) noexcept;

    // 결과 창에 `Result<Actor>`를 쓴다(code 0이면 actor 값).
    static sparks::VmFaultKind WriteResult(sparks::VmHostCall& call, uint64 code,
                                           uint64 actor) noexcept;
    // 실패를 Warning으로 남기고 `Error.SpawnFailed`를 쓴다.
    sparks::VmFaultKind Fail(sparks::VmHostCall& call, const Guid& asset, StringView why) noexcept;

    ScriptAssetBridge* assets_ = nullptr;
    ScriptSession* session_ = nullptr;
    ScriptRuntime* runtime_ = nullptr;
    uint64 spawnCalls_ = 0;
    uint64 spawnFailures_ = 0;
};

} // namespace rocks
