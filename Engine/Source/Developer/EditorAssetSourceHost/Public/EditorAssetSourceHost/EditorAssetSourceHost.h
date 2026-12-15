#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorAssetSourceHost/EditorAssetSourceHostDesc.h>

// 에디터 에셋 원천 호스트다(Docs/Design/RocksStrata 39.3절 2, STD211–STD215). 원천
// (EditorAssetSource — AssetSystem 22장 SP-AS5)이 쓰는 원천 전용 재료(쿠킹 설정·너겟 캐시·hook
// 표·처리기 표·scheduler)를 열고, 원천을 Initialize하고, 머티리얼 셰이더 묶음 구독자를 붙이고,
// 준비 서비스(AssetPrepareService)를 모듈 서비스 표에 올린다. Sandbox와 Strata 셸이 같이 쓴다.
//
// 사용 예(Sandbox):
//   EditorAssetSourceHost host;
//   if (auto started = host.Start(desc); !started) { return 1; }   // Error 로그는 호스트가 남긴다
//   ... 프레임마다 host.Tick() ...
//   engine.Shutdown();                                              // 준비자를 먼저 놓는다
//   host.Stop();
//
// 순서 계약:
// - Start는 원천을 쓰는 Engine(EngineAssets)보다 먼저다. 구독자는 Start 때만 붙는다(원천은 첫
//   client 뒤 listener를 받지 않는다). 셰이더 타입 등록부는 Start 때 Freeze 전이어도 되고(엔진
//   모듈이 Engine Initialize 동안 등록한다) 첫 Tick 전에는 Freeze돼 있어야 한다.
// - Stop은 서비스로 준비자를 받은 Engine을 끝낸 뒤다(준비자가 남았으면 서비스 파괴가
//   platform::Fatal이다).
// 스레드: 모든 함수는 호스트를 만든 스레드(Sandbox Game·셸 UI)에서 부른다.
// 한계: 호스트 타입 세션의 TypeRegistry가 바뀌면(모듈 적재) 원천을 다시 만들어야 한다. 호스트는
// 스스로 다시 만들지 않는다(Stop·Start).
namespace rocks {

class EditorAssetSource;

class ROCKS_EDITORASSETSOURCEHOST_API EditorAssetSourceHost final {
public:
    EditorAssetSourceHost() noexcept;
    // Stop을 부른다.
    ~EditorAssetSourceHost();
    EditorAssetSourceHost(const EditorAssetSourceHost&) = delete;
    EditorAssetSourceHost& operator=(const EditorAssetSourceHost&) = delete;

    // 원천을 연다(39.3절 2 "Start 순서"): 인자 검사 → 쿠커 모듈 → 설정 읽기 → 너겟 캐시 → hook →
    // 처리기 → scheduler → 원천 Initialize(호스트가 DB 잠금을 그동안만 잡는다) → 구독자 → 서비스.
    // 실패하면 그 단계 이름과 오류를 Error 로그("The editor asset source could not start at
    // {Stage} ({Error})")로 남기고 잡은 것을 모두 놓는다(다시 부를 수 있다).
    // 오류: 필수 칸 null·빈 장치 칸·엔진 전용 배치·엔진 설정 디렉터리 없음·shaderTypes가 있는데
    // materialParts 없음·이미 실행 중은 InvalidArgument. 쿠커 모듈 싣기 오류, 설정 파일 거부
    // (InvalidArgument — 파일·칸을 Error 로그에 넣는다)·읽기 오류, 너겟 설정 오류, 등록 오류,
    // 다른 프로세스나 셸 쓰기 범위가 DB 잠금을 쥠 Busy, 원천 Initialize 오류(장치 backend가 호스트
    // 프로필에 없음 InvalidArgument 등), 구독자 생성 오류, 이미 다른 준비 서비스가 있음은 그 오류,
    // 할당 실패.
    Result<void> Start(const EditorAssetSourceHostDesc& desc) noexcept;

    // 실행 중이면 원천 Tick을 한 번 부른다(아니면 무동작). 원천 오류는 Error 로그이고 같은 오류
    // 코드가 이어지면 처음 한 번만 남긴다(다른 코드나 성공 뒤에는 다시 남긴다). 구독자가 있는데
    // shaderTypes가 Freeze되지 않았으면 Fatal이다(계약 위반 — STD214).
    void Tick() noexcept;

    // 원천에 쿠킹할 준비 기록이 있는지다(Describe의 pendingRecords — 실행 중이 아니면 거짓). 셸은
    // 참인 동안 프레임 간격을 짧게 둔다.
    bool HasPendingWork() const noexcept;

    // 서비스 표에서 내리고 Start의 역순으로 놓는다(실행 중이 아니면 무동작).
    void Stop() noexcept;

    bool IsRunning() const noexcept;

    // 실행 중인 원천이다(아니면 null — 진단·시험).
    EditorAssetSource* Source() noexcept;

    // 머티리얼 셰이더 묶음 구독자를 붙였는지다.
    bool HasMaterialBundles() const noexcept;

    // 구현 상태다(모듈 안에서만 정의를 본다).
    struct Impl;

private:
    UniquePtr<Impl> impl_;
    // 마지막으로 남긴 Tick 오류다(None이면 없음).
    ErrorCode lastTickError_ = ErrorCode::None;
};

} // namespace rocks
