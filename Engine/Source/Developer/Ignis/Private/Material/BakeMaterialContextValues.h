#pragma once

#include "BakeContextField.h"
#include "BakeContextSource.h"
#include "BakeMaterialStatus.h"

#include <Base/Types.h>

// 문맥 값의 굽기 규칙이다(Docs/Design/Ignis 14.9.3절 — BakeMaterialContextValues). 번호는
// MaterialSchema MaterialContextValues() 번호와 같다(IR Extern 즉시값 [0]). IG4a1은 상태와
// 인스턴스 열을 두고, IG4a3이 값 출처를 더한다(공급 BakeMaterialSupply가 읽는다).
namespace rocks::bake_material {

// 규칙 상수의 성분 수다.
inline constexpr uint32 BakeContextComponents = 4;

struct BakeContextRule {
    BakeMaterialStatus status = BakeMaterialStatus::Exact;
    // 읽으면 그 조합은 인스턴스 공간이다(14.9.1절 "공간 판정"). TexCoord는 채널 피연산자로 정한다
    // (여기서는 거짓 — 훑기가 본다).
    bool instance = false;
    // 굽기 값의 출처와, 출처가 Geometry·Primitive·View일 때 값의 종류다.
    BakeContextSource source = BakeContextSource::TypeDefault;
    BakeContextField field = BakeContextField::None;
    // 출처가 Constant일 때의 값이다(Bool은 0이 아니면 참).
    float constant[BakeContextComponents] = {0.0f, 0.0f, 0.0f, 0.0f};
    // 표본점마다 다른 값이다. IR 빈도는 view 값을 Instance로 두므로(MaterialSystem 6.9절) 평가기가
    // 이 표시로 칸을 넓힌다(격자 위치 값 — PixelPosition 등).
    bool perLane = false;
    // 같은 메시와 재질을 쓰는 인스턴스끼리도 값이 다르다: world 공간 값, 변환, 거울 부호,
    // PerInstance*. 표면을 나눠 쓰는 인스턴스는 대표의 값으로 굳는다(14.8.11절).
    bool dependsOnTransform = false;
};

// 문맥 값 index의 규칙이다. 테이블 밖 번호는 Contract다.
ROCKS_IGNIS_API BakeContextRule ContextRule(uint32 index) noexcept;

// TexCoord 문맥 값의 번호다(채널 피연산자 규칙 — 14.9.1절).
ROCKS_IGNIS_API uint32 TexCoordContextIndex() noexcept;

// PixelNormal 문맥 값의 번호다(Normal 진입점은 이 값이 닿을 때만 훑는다 — 14.9.1절 개정 31).
uint32 PixelNormalContextIndex() noexcept;

// TwoSidedSign 문맥 값의 번호다(대표 노멀 부호 — 평가기가 공급을 부른다, 14.9.2절 IG4a2b).
uint32 TwoSidedSignContextIndex() noexcept;

// CameraVector·ReflectionVector의 번호다(평가기가 앞의 것으로 뒤의 것을 만든다 — 14.14.4절).
uint32 CameraVectorContextIndex() noexcept;
uint32 ReflectionVectorContextIndex() noexcept;

} // namespace rocks::bake_material
