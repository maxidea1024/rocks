#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <Prefab/PrefabResolve.h>

// PrefabAsset 쿠킹 처리기와 레벨 배치 쿠커가 함께 쓰는 부품이다(Docs/Design/Prefab/29-Pf8Cook.ko.md
// 16.37.2·16.37.3절).
namespace rocks::prefab_cook {

inline constexpr LogCategory LogPrefabCook{"PrefabCook"};

// 쿠커 공급의 사용자 값이다(쿠킹 대상 자신은 열린 패키지, 그 밖 prefab은 의존 열기).
struct CookSources {
    CookContext* context = nullptr;
};

// 쿠킹 대상 프로파일 id다(문맥에 프로파일이 없으면 빈 글 — 플랫폼별 값을 풀지 않는다).
inline StringView ProfileIdOf(const CookContext& context) noexcept {
    return context.profile != nullptr ? context.profile->id.View() : StringView();
}

// context의 쿠커 공급이다(user는 공급을 쓰는 동안 산다).
PrefabResolveSources MakeCookSources(CookSources& user, ObjectRegistry& registry) noexcept;

// context.failure를 (code, error, asset = 쿠킹 대상, related)로 채우고 error로 실패한다.
Result<void> Fail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                  AssetId related = {}) noexcept;

// 아래 호출의 진단을 그대로 옮긴다(빈 asset은 쿠킹 대상으로 채운다).
Result<void> Forward(CookContext& context, const AssetDiagnostic& diagnostic,
                     ErrorCode error) noexcept;

// override 진단 항목 종류의 로그 이름이다.
const char* EntryKindName(PrefabOverrideEntryKind kind) noexcept;

} // namespace rocks::prefab_cook
