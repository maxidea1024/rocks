#pragma once

#include <AssetCooker/CookArtifacts.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Span.h>

// 에디터 원천의 준비·항목 변화를 듣는 쪽이다(Docs/Design/AssetSystem 22.4절 5 "SP-AS6 연결",
// 22.4.1 AS5e1). 머티리얼 셰이더 묶음 공급자(MaterialSystem 11.6절)가 원천을 만든 직후, 첫
// client보다 먼저 EditorAssetSource::AddListener로 붙는다.
//
// 사용 예:
//   class MaterialCookListener final : public EditorAssetSourceListener { ... };
//   MaterialCookListener listener;
//   auto token = source.AddListener(listener);   // CreateClient 전에
//   ...
//   source.RemoveListener(token.Value());         // 원천을 파괴하기 전에
//
// 호출: 원천 스레드(Game)에서만 부른다(Inline 방식). Thread 방식(기본)의 OnPrepared는 준비
// 스레드에서 부르고 호출 중 표지를 세우지 않는다(22.4.2 6절):
//   - 안에서 원천·client를 부르지 않는다. 다른 스레드라 Result 함수는 WrongThread이고 그 밖
//     (Status·Release·DestroyClient·RemoveListener·접근자·DeliveredEntries)은 platform::Fatal이다.
//   - Game 스레드 일을 기다리지 않는다(Game이 CookAndDeliver·RemoveListener·원천 파괴에서 이 일을
//     기다릴 수 있다 — 교착).
//   - 순서: 한 기록의 OnPrepared는 그 기록을 넘기는 OnEntriesChanged보다 먼저 끝나고, 서로
//     겹치지 않는다. 다른 기록의 OnPrepared와 OnEntriesChanged는 동시에 돌 수 있다 — 둘이 같은
//     상태를 쓰면 listener가 잠근다.
// Inline 호출 동안 원천·client의 상태 변경 함수는 WrongContext
// (Result 함수) 또는 platform::Fatal(Release·DestroyClient·RemoveListener)이고, 읽기 함수
// (Describe·접근자·Status·FindByPath·AssetType·PrimaryInfo·DeliveredEntries)는 된다. 인자 포인터는
// 호출 동안만 유효하다. listener 안에서 이 원천을 쓰는 AssetManager의 Pump·Release(lease·티켓
// 놓기)를 부르지 않는다 — 준비자 Release가 platform::Fatal("EditorAssetSource called from a
// listener")이 된다(OnPrepared는 AssetManager 콜백 밖이라 AssetManager가 먼저 막지 않는다).
namespace rocks {

class EditorAssetSourceClient;

// AddListener가 주는 토큰이다(RemoveListener에 넘긴다). generation 0은 빈 값이다.
struct EditorAssetSourceListenerToken {
    uint32 slot = 0;
    uint32 generation = 0;
};

class EditorAssetSourceListener {
public:
    // 준비 기록 하나가 Cooked가 됐다(넘기기 전 — 쿠킹 0, 모두 재사용인 것도 부른다. 실패한 기록은
    // 부르지 않는다). request.packages는 그 준비의 항목 전부(폐포 — AssetId 엄격 오름차순)이고
    // 넘길 때 빠질 수 있다(실제 보유는 OnEntriesChanged가 정한다). editorPackages에서 listener가 연
    // 패키지는 listener가 CloseOpened로 닫는다(CookArtifactRequest 계약).
    virtual void OnPrepared(const CookArtifactRequest& request) noexcept = 0;

    // client가 자기 AssetManager 표에 항목을 넘겼다(sink AddEntries 성공 직후). removed는 덮인 옛
    // 항목과 remove한 항목, added는 새 항목이다(둘 다 id 오름차순 — 같은 항목이라 뺀 것은 없다).
    // 상주한 항목이 지난 판이 되면(AssetManager::RefreshAssets — 22.9절) 그 항목을 added로 한 번 더
    // 부르고, 지난 판이 내려가면 removed로 부른다. 그래서 보유는 (id, cookKey)마다 수로 센다.
    // client 파괴 때는 그 client가 넘긴 항목 전부가 removed다. 호출 문맥은 client Pump 안(프레임
    // 안일 수 있다)이므로 무거운 일은 표시만 하고 미룬다.
    virtual void OnEntriesChanged(const EditorAssetSourceClient& client,
                                  Span<const CookedManifestEntry* const> removed,
                                  Span<const CookedManifestEntry* const> added) noexcept = 0;

protected:
    ~EditorAssetSourceListener() = default;
};

} // namespace rocks
