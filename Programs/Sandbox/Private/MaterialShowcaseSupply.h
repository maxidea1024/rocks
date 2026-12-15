#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {
class RenderSceneConnection;
}

namespace rocks::render {
class EngineShaderHost;
}

namespace sandbox {

// 머티리얼 하나의 공급 판정이다(Docs/Design/MaterialSystem 11.6절 MDS-4 세부).
enum class ShowcaseSupplyState : rocks::uint8 {
    // 장면 연결이 아직 모르거나(쓰이지 않음) 자원을 기다린다.
    Loading,
    // 묶음이 채택 게시에 없고 공급자가 컴파일 중이다(Pending·Ready).
    Compiling,
    // 묶음이 렌더 lane 채택 게시에 있다.
    Supplied,
    // 로드 실패·형식 artifact 없음·공급자 Failed·공급자가 묶음을 모름(Unknown).
    Failed
};

const char* ShowcaseSupplyStateName(ShowcaseSupplyState state) noexcept;

// 한 판정의 머티리얼 수다.
struct ShowcaseSupplyCounts {
    rocks::uint32 supplied = 0;
    rocks::uint32 compiling = 0;
    rocks::uint32 loading = 0;
    rocks::uint32 failed = 0;

    bool operator==(const ShowcaseSupplyCounts&) const noexcept = default;
};

// 원천 모드 쇼케이스의 셰이더 공급 판정이다(Docs/Design/MaterialSystem 11.6절 MDS-4 세부).
// 쇼케이스가 스폰한 머티리얼마다 장면 연결·렌더러와 같은 규칙(JudgeRenderSceneShaderReadiness)으로
// 공급 상태를 가리고, Loading·Compiling이 0이고 원천에 남은 일이 없는 첫 프레임을 "가라앉음"으로
// 기록한다. `--capture-after-supply`가 그 프레임 뒤에 화면을 찍는다 — 프레임 수 대신 사건으로
// 맞춰 시간 운에 기대지 않는다.
//
// 사용 예(호스트 — 게임 lane, Engine 프레임 끝):
//   MaterialShowcaseSupply supply(allocator);
//   (void)supply.SetMaterials(spawnedMaterials.View());   // PopulateMaterialShowcase 출력
//   if (supply.Update(connection, shaderHost, source.HasPendingWork(), frame) &&
//       supply.IsSettled()) {
//       captureAt = supply.SettledFrame() + k;
//   }
//
// 로그: 수가 바뀐 판정 프레임마다 Info 한 줄, 처음 가라앉은 프레임에 Info 한 줄, Failed는
// 머티리얼마다 Error 한 번이다.
//
// 한계: 가라앉음은 묶음 공급(렌더 lane이 채택해 게시함)만 보장한다. 렌더러가 따로 보는 pass 갖춤·
// 텍스처 대기는 보지 않는다 — 그림은 캡처로 확인한다.
//
// 스레드: 게임 lane 전용이다.
class MaterialShowcaseSupply final {
public:
    // allocator는 머티리얼 목록 저장소이고 이 객체보다 오래 산다.
    explicit MaterialShowcaseSupply(rocks::Allocator& allocator) noexcept;
    MaterialShowcaseSupply(const MaterialShowcaseSupply&) = delete;
    MaterialShowcaseSupply& operator=(const MaterialShowcaseSupply&) = delete;

    // 판정할 머티리얼을 정한다(null id·중복은 건너뛴다). 판정 상태를 처음으로 되돌린다.
    // 오류: 할당 실패 OutOfMemory(목록은 비워진다).
    rocks::Result<void> SetMaterials(rocks::Span<const rocks::AssetId> materials) noexcept;

    // 한 프레임을 판정한다. sourceBusy는 원천 호스트 HasPendingWork다. 판정했으면 참이다.
    // 게시 출처가 Provider가 아니거나(쿠킹 실행·lane이 아직 열리지 않음) 판정 중 게시 세대가 바뀌면
    // 거짓이고 상태를 그대로 둔다(다음 프레임에 다시 본다). 이미 가라앉았어도 판정은 계속한다(수
    // 로그) — SettledFrame은 처음 값을 유지한다.
    bool Update(const rocks::RenderSceneConnection& connection,
                const rocks::render::EngineShaderHost& host, bool sourceBusy,
                rocks::uint64 frame) noexcept;

    bool IsSettled() const noexcept {
        return settled_;
    }

    // 처음 가라앉은 프레임이다(가라앉기 전 0).
    rocks::uint64 SettledFrame() const noexcept {
        return settledFrame_;
    }

    // 마지막 판정의 수다(판정 전에는 모두 0).
    const ShowcaseSupplyCounts& Counts() const noexcept {
        return counts_;
    }

    rocks::usize MaterialCount() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        rocks::AssetId material;
        // 이번 판정의 상태와 Failed 까닭이다(로그 — 판정 세대가 맞을 때만 쓴다).
        ShowcaseSupplyState state = ShowcaseSupplyState::Loading;
        const char* reason = "";
        // Failed Error를 이미 남겼는가다(머티리얼마다 한 번).
        bool failureLogged = false;
    };

    rocks::Array<Entry> entries_;
    ShowcaseSupplyCounts counts_;
    bool judged_ = false;
    bool settled_ = false;
    rocks::uint64 settledFrame_ = 0;
};

} // namespace sandbox
