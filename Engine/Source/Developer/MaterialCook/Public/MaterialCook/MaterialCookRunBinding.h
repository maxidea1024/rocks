#pragma once

#include <MaterialCook/MaterialShaderBundles.h>

// 쿠킹 명령 범위의 원천 연결이다(Docs/Design/MaterialSystem 12.8절 MS3d4).
namespace rocks {

// 명령 동안 원천에 실행 안 표·다시 만들기 hook을 거는 범위다(만들 때 걸고 없앨 때 뗀다).
//
// 사용 예(호스트 — 쿠킹 명령 동안):
//   MaterialShaderBundleTable bundles(allocator);
//   MaterialCookRunBinding binding(MaterialCookShaderBundles(), &bundles, &rebuilder, formats);
//   if (!binding.Bound()) { /* 다른 명령이 이미 걸었다 */ }
class MaterialCookRunBinding {
public:
    MaterialCookRunBinding(MaterialShaderBundles& source, MaterialShaderBundleTable* table,
                           MaterialShaderSetRebuilder* rebuilder,
                           Span<const shader::ShaderFormatFacts> formats = {}) noexcept
        : source_(&source), bound_(static_cast<bool>(source.Bind(table, rebuilder, formats))) {
    }

    ~MaterialCookRunBinding() {
        if (bound_) {
            source_->Unbind();
        }
    }

    MaterialCookRunBinding(const MaterialCookRunBinding&) = delete;
    MaterialCookRunBinding& operator=(const MaterialCookRunBinding&) = delete;

    bool Bound() const noexcept {
        return bound_;
    }

private:
    MaterialShaderBundles* source_;
    bool bound_;
};

} // namespace rocks
