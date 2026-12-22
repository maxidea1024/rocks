#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <IgnisCore/IgnisDiagnosticCode.h>
#include <IgnisCore/IgnisDiagnosticSeverity.h>
#include <Object/AssetId.h>
#include <StaticLighting/LightBakeKey.h>
#include <World/EntityRef.h>

namespace rocks {

// 굽기 진단 하나다(Docs/Design/Ignis 4.6·14.8.5절). 추출이 모으고 굽기 시작 화면(IG7)이 객체
// 링크와 함께 보여 준다. 메시지 문구는 code와 detail로 만든다(코드마다 detail 뜻이 다르다 —
// 14.8.5절 테이블).
//
// 예:
//   for (const BakeDiagnostic& item : result.diagnostics) {
//       if (item.severity == IgnisDiagnosticSeverity::Error) { /* 굽기 막힘 */ }
//   }
struct BakeDiagnostic {
    explicit BakeDiagnostic(Allocator& allocator) noexcept : object(allocator) {
    }

    IgnisDiagnosticCode code = IgnisDiagnosticCode::NothingToBake;
    IgnisDiagnosticSeverity severity = IgnisDiagnosticSeverity::Info;
    // 진단이 가리키는 객체다(World 안 Entity ID와 Actor 아래 경로). 없으면 entity가 빈 Guid다.
    EntityRef object;
    // object의 굽기 키다(정렬 키 — object가 없으면 0).
    LightBakeKey objectKey;
    // 코드마다 뜻이 정해진 값이다(14.8.5절).
    uint64 detail = 0;
    // 문구에 더 넣는 값이다. worker의 진단만 쓴다(ignis::BakeRunDiagnostic::values).
    uint64 values[2] = {};
    // 진단이 가리키는 에셋이다(머티리얼 진단은 조합 머티리얼 — 14.9.8절). 없으면 빈 값이다.
    AssetId asset;
    // 머티리얼 그래프 노드다(IR 값의 원인 위치 — 14.9.8절). 없으면 빈 값이다.
    Guid node;
};

} // namespace rocks
