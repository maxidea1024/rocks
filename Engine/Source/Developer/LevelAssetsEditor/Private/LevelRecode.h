#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Text/StringView.h>
#include <LevelAssets/LevelBody.h>
#include <World/LevelStrip.h>

// 편집 구성 레벨 본문을 Cooked 구성으로 다시 쓴다(Docs/Design/LevelPackage 4.1절 쿠킹, Docs/Design/
// RocksStrata/35-Tryout.ko.md STD176 Tryout 복제 — 같은 변환).
namespace rocks::level_detail {

// 다시 쓰기의 결과 진단이다.
struct LevelRecodeReport {
    // 실패한 본문 진단이다(해석·검증 실패의 에셋 진단 코드 — 그 밖은 None).
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    // 쿠킹 검증 위반 수다(위반으로 실패했을 때만 0이 아니다).
    uint64 violations = 0;
    // 뺀 EditorOnly 객체 수다(성공했을 때).
    LevelStripResult stripped{};
    // Strip 뒤 배치 원소 payload 안 Soft 값 수다(같은 값은 하나 — placementSoftHooks를 줬을 때만,
    // Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.3절 N6).
    usize placementSoftValues = 0;
};

// editorBytes(편집 구성 graph v2 본문, tables는 그 타입 표)를 registry의 타입·이름 pool로 정책 없는
// 임시 Registry에 해석하고 EditorOnly 클래스 객체를 뺀 뒤(StripEditorOnlyLevelObjects) Cooked
// 구성으로 다시 인코딩해 out에 둔다. 임시 Registry는 이 호출 안에서 context로 만들고
// 닫는다(용도마다 다른 값 — 쿠커와 Tryout의 문맥을 나눈다). use는 로그에 쓰는 용도
// 이름이다("cooking", "tryout"). placementSoftHooks를 주면 Strip한 Level의 배치 원소 payload 안
// Soft 값을 그 표의 배치 Soft 값 hook으로 세어 report.placementSoftValues에 둔다(쿠킹 — 표에 hook이
// 없는 원소 타입은 Warning). 소유 스레드(registry 소유) 전용이다.
//
// 오류: 본문 해석·검증 오류(report.code에 진단 — CorruptPackage 등, 모르는 타입 NotFound),
// 쿠킹 검증 위반 InvalidArgument(위반마다 Error 로그, report.violations), Strip·인코딩 오류,
// 배치 Soft 값 세기의 할당 실패(그 밖의 세기 실패는 Error 로그 뒤 계속 — 흔적용),
// 임시 Registry 닫기 오류, 할당 실패.
Result<void> RecodeLevelBodyCooked(Allocator& allocator, ObjectRegistry& registry, AssetId asset,
                                   Span<const uint8> editorBytes, const WorldBodyTables& tables,
                                   ContextId context, StringView use, LevelBodyEncodeResult& out,
                                   LevelRecodeReport& report,
                                   const AssetTypeHookTable* placementSoftHooks = nullptr) noexcept;

} // namespace rocks::level_detail
