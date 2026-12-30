#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialGeneratedSource.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslationInput.h>
#include <MaterialCook/MaterialTranslationValue.h>

// 패키지와 너겟 없이 번역 값을 만드는 공통 부분이다(노드 그림 — MaterialEditor 12.5b절, 플랫폼 통계
// — 14.5절 MED95). 쿠킹 처리기는 의존 검사와 너겟이 섞여 있어 따로 둔다.
namespace rocks::detail {

struct MaterialTranslationRun {
    explicit MaterialTranslationRun(Allocator& allocator) noexcept
        : translation(allocator), source(allocator), value(allocator) {
    }

    // 셰이더로 쓸 수 있는 원문까지 나왔는가다. 아니면 까닭은 두 진단 목록에 있다.
    bool IsReady() const noexcept {
        return translation.succeeded && source.succeeded;
    }

    material::MaterialTranslation translation;
    material::MaterialGeneratedSource source;
    // IsReady일 때만 뜻이 있다.
    MaterialTranslationValue value;
};

// input을 번역해 out을 채운다(out은 새 객체여야 한다). 번역이 품질을 읽지 않았으면 셰이더의 품질은
// None이다. 그래프의 잘못은 오류가 아니다. 오류: TranslateMaterial과 원문 쓰기, 상수, 특성의 오류.
Result<void> RunMaterialTranslation(Allocator& allocator,
                                    const material::MaterialTranslationInput& input,
                                    MaterialTranslationRun& out) noexcept;

} // namespace rocks::detail

#endif // ROCKS_WITH_EDITOR_DATA
