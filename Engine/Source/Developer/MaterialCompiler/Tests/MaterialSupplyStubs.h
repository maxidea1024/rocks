#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialContextSource.h>
#include <MaterialSchema/MaterialContextValue.h>

// 시험 pass의 공급 stub 매크로다(Docs/Design/MaterialSystem 7.8절 — 시험 pass는 값을 실행하지
// 않는다). 공급 전부 퍼뮤테이션이 정의해야 하는 함수형 문맥 값(MaterialPass<이름>·이전 프레임
// 판)마다 0 값 매크로를 out 끝에 붙인다. 문맥 값 표에서 만들어 표와 늘 맞는다. 머티리얼 컴파일 모음
// 시험과 Ignis WARP 대조 하네스(Docs/Design/Ignis 14.9.2절 IG4a2c)가 같이 쓴다.
//
// skipped는 현재 프레임 stub(MaterialPass<이름>)을 내지 않을 문맥 값 이름이다(pass가 그 pass 함수를
// 직접 정의할 때 — 예: WARP 하네스의 TexCoord). 이전 프레임 판(MaterialPassPrevious<이름>)은 그대로
// 낸다. 이름이 표에 없으면 아무것도 빼지 않는다. skippedFeatures의 공급 기능은 두 판 모두 내지
// 않는다 (pass가 그 기능의 공급 헤더를 include할 때 — 예: MaterialPassParticleSupply.rsh).
//
// 사용 예:
//   StringBuilder<> stubs(allocator);
//   const StringView skipped[] = {"TexCoord"};
//   if (auto appended = AppendMaterialSupplyStubs(stubs, skipped); !appended) { ... }
//
// 오류: 할당 실패(out의 상태).
namespace rocks::material_supply_stubs {

inline Result<void> AppendMaterialSupplyStubs(
    StringBuilder<>& out, Span<const StringView> skipped = {},
    Span<const material::MaterialContextFeature> skippedFeatures = {}) noexcept {
    out << "// Test pass supply stubs (Docs/Design/MaterialSystem 7.8).\n";
    for (const material::MaterialContextValue& value : material::MaterialContextValues()) {
        const StringView type = material::MaterialContextTypeName(value.type);
        if (value.form != material::MaterialContextValueForm::Function || type.IsEmpty()) {
            continue;
        }

        bool skipFeature = false;
        for (const material::MaterialContextFeature feature : skippedFeatures) {
            skipFeature = skipFeature || value.feature == feature;
        }

        if (skipFeature) {
            continue;
        }

        bool skip = false;
        for (const StringView name : skipped) {
            skip = skip || value.name == name;
        }

        for (uint32 variant = 0; variant < (value.hasPrevious ? 2u : 1u); ++variant) {
            if (variant == 0 && skip) {
                continue;
            }

            out << "#define MaterialPass" << (variant == 1 ? StringView("Previous") : StringView())
                << value.name << "(c";
            for (uint8 argument = 0; argument < value.argumentCount; ++argument) {
                out << ", a" << argument;
            }

            out << ") ((" << type << ")0)\n";
        }
    }

    return out.Status();
}

} // namespace rocks::material_supply_stubs
