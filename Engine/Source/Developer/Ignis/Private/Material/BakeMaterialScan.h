#pragma once

#include "BakeScanTexture.h"
#include "BakeSkyReads.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrOp.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material {

class IrModule;
struct MaterialTraitsDesc;

} // namespace rocks::material

// 번역 모듈 훑기다(Docs/Design/Ignis 14.9.1절 "연산 상태 검사"·"공간 판정"). 굽기가 쓰는 진입점
// 결과(표면 용도는 Surface의 BaseColor·Emissive·Normal·ShadingModel, Opacity, OpacityMask,
// Normal, Vertex의 CustomizedUv 칸. 구름 용도는 소멸·albedo·발광·AO와 고급 볼륨 출력 0–6 —
// 14.13.3절. 하늘 용도는 발광과 CustomizedUv, 읽히는 Normal — 14.14.6절. HLOD 용도는
// FindBakeHlodRoots — 14.9.12절)에서 닿는 값만 본다. 용도와
// 문맥 값 규칙은 테이블에서 온다. 평가 전에 조합(번역)마다 한 번 한다.
//
// 사용 예:
//   BakeMaterialScan scan(allocator);
//   if (auto scanned = ScanBakeMaterial(translation.module, traits, table, scan); !scanned) { ... }
//   for (const BakeScanSite& site : scan.unsupported) { /* Error IGN005 detail site.Detail() */ }
//
// 스레드: 값만 읽는다(모듈을 바꾸지 않는다).
namespace rocks::bake_material {

class BakeContextTable;

inline constexpr uint32 NoContextValue = NumericLimits<uint32>::Max();
// 진단 detail에서 문맥 값 번호의 bit 위치다(연산 번호는 하위 8 bit).
inline constexpr uint32 ContextDetailShift = 8;

// 훑기가 찾은 값 하나다.
struct BakeScanSite {
    material::IrOp op = material::IrOp::Constant;
    // Extern이면 문맥 값 번호, 아니면 NoContextValue다.
    uint32 context = NoContextValue;
    // 값의 원인 그래프 노드다(IrSite::node).
    Guid node;

    // IGN005·IGN021 detail이다: 연산 번호(하위 8 bit) | 문맥 값 번호 << 8(Extern일 때).
    uint64 Detail() const noexcept {
        const uint64 op8 = static_cast<uint64>(op);
        return context == NoContextValue
                   ? op8
                   : op8 | (static_cast<uint64>(context) << ContextDetailShift);
    }

    friend constexpr bool operator==(const BakeScanSite&, const BakeScanSite&) noexcept = default;
};

struct BakeMaterialScan {
    explicit BakeMaterialScan(Allocator& allocator) noexcept
        : unsupported(allocator), textures(allocator), sizedTextures(allocator) {
    }

    // 정점 색이나 world 위치처럼 인스턴스마다 다른 값이 하나라도 닿는다. 채널마다의 공간은
    // ResolveBakeSurfaceSpaces가 정한다(14.9.11절).
    bool readsInstance = false;
    // 처음 닿은, 인스턴스의 변환에 기대는 값이다(BakeContextRule::dependsOnTransform). 표면을 나눠
    // 쓰면 대표의 값으로 굳는다(Info IGN047).
    Optional<BakeScanSite> transform;
    // 미지원 값이다(값 번호 순, (노드, 연산, 문맥 값)마다 하나 — Error IGN005).
    Array<BakeScanSite> unsupported;
    // 처음 닿은 근사 값이다(값 번호 순 — Info IGN021 조합마다 한 번).
    Optional<BakeScanSite> approximate;
    // 처음 닿은 미분 값(Ddx·Ddy, gather가 아닌 Implicit·Bias mip 텍스처 표본)이다. 정점에서
    // 평가하면 근사다(14.9.2절 — 부르는 쪽이 평가 방식을 보고 IGN021로 낸다).
    Optional<BakeScanSite> derivative;
    // 그 가운데 처음 닿은 Ddx·Ddy다. 텍스처의 mip은 sky 재질에서 근사가 아니라 정한 규칙이다(결정
    // IGD94).
    Optional<BakeScanSite> explicitDerivative;
    // 처음 닿은 SubsurfaceProfile 연산이다. 굽기는 늘 기본 행을 쓰므로(결정 IGD53) 런타임 행이 다를
    // 수 있으면 근사다(ProfileApproximate).
    Optional<BakeScanSite> profile;
    // 번역에 null 아닌 SubsurfaceProfile 연산이 있다(닿지 않은 것도 본다 — null 연산은 단계 순 첫
    // profile을 쓰므로 연산 하나만 보고 정할 수 없다).
    bool assignsProfile = false;
    // 하늘 용도가 읽는 하늘 자료다. 다른 용도는 비어 있다.
    BakeSkyReads skyReads;

    // 닿은 값이 읽는 custom primitive data다(번호마다 1 bit). 표면 키와 레벨 지문이 이 번호의 값만
    // 쓴다.
    uint64 customPrimitiveData = 0;

    // 닿은 텍스처 slot이다(읽는 값의 번호 순으로 처음 닿은 순, 겹치지 않음 — 14.9.4절 "훑기").
    Array<BakeScanTexture> textures;
    // 닿은 TextureSize가 크기를 읽는 텍스처 slot이다(처음 닿은 순, 겹치지 않음). 상수 블록 평가가
    // 이 slot의 크기만 요구한다(EvaluateBakeMaterialConstants).
    Array<uint32> sizedTextures;
    // 처음 만난 계약 위반(모듈에 남은 SurfaceRef·AttributesRef·AggregateRef·WorldPositionTile, 범위
    // 밖 피연산자·문맥 값 번호, 텍스처가 아닌 TextureSize·TextureSample 피연산자, decal 표본)이다
    // (Error IGN033 detail 3).
    Optional<BakeScanSite> contract;

    // profile 행이 조합의 런타임 행과 다를 수 있는지다(IGN021). overridden은 그 조합의 인스턴스
    // 사슬에 profile override가 있는지다.
    bool ProfileApproximate(bool overridden) const noexcept {
        return profile.HasValue() && (assignsProfile || overridden);
    }

    // 조합의 근사 진단 위치다(IGN021은 조합마다 하나): 처음 닿은 근사 값, 없으면 런타임 행과 다를
    // 수 있는 profile, 없으면 정점에서 평가하는 채널이 처음 닿는 미분(vertexDerivative, 없으면
    // null)이다. 근사가 없으면 null이다.
    const BakeScanSite* ApproximateSite(bool overridesProfile,
                                        const BakeScanSite* vertexDerivative) const noexcept {
        if (approximate.HasValue()) {
            return &approximate.Value();
        }

        if (ProfileApproximate(overridesProfile)) {
            return &profile.Value();
        }

        return vertexDerivative;
    }

    // 하늘 용도(점마다 평가)의 근사 진단 위치다(14.14.3절). 근사가 없으면 null이다.
    const BakeScanSite* SkyApproximateSite() const noexcept {
        if (approximate.HasValue()) {
            return &approximate.Value();
        }

        return explicitDerivative.HasValue() ? &explicitDerivative.Value() : nullptr;
    }
};

// 훑을 뿌리다.
enum class BakeScanRoots : uint8 {
    // 용도가 쓰는 모든 결과다.
    All = 0,
    // 표면 용도의 clip(OpacityMask)뿐이다. 하늘에 찍는 sky 재질은 발광을 점마다 평가하므로 구운
    // 값의 근사는 clip만 알린다(14.14.6절).
    Clip = 1
};

// module을 훑어 out을 채운다(앞 값을 비운다). traits는 그 번역의 유효 traits다(world 노멀
// 공간 판정). table은 쓰는 용도로 채운 규칙이다. 오류: table이 비었음(InvalidArgument), 할당 실패.
ROCKS_IGNIS_API Result<void> ScanBakeMaterial(const material::IrModule& module,
                                              const material::MaterialTraitsDesc& traits,
                                              const BakeContextTable& table, BakeMaterialScan& out,
                                              BakeScanRoots roots = BakeScanRoots::All) noexcept;

// values(모듈의 값 번호, NoIrValue는 건너뜀)에서 닿는 값만 훑는다. 표면의 채널마다 공간을 정할 때
// 쓴다(ResolveBakeSurfaceSpaces).
//
// 사용 예:
//   const material::IrValueId mask[] = {roots.opacityMask};
//   auto scanned = ScanBakeMaterialValues(module, table, mask, scan);
//   if (scanned && scan.readsInstance) { /* opacity는 인스턴스 공간이다 */ }
// 오류: table이 비었거나 번호가 범위 밖(InvalidArgument), 할당 실패.
Result<void> ScanBakeMaterialValues(const material::IrModule& module, const BakeContextTable& table,
                                    Span<const material::IrValueId> values,
                                    BakeMaterialScan& out) noexcept;

} // namespace rocks::bake_material
