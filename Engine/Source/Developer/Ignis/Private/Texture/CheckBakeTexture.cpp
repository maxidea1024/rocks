#include "CheckBakeTexture.h"

#include "BakeTextureSource.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::bake_texture {

BakeTextureCheck CheckBakeTextureClass(material::IrTextureKind slot, material::IrTextureKind kind,
                                       bool isRenderTarget) noexcept {
    if (kind == material::IrTextureKind::None || kind != slot) {
        return BakeTextureCheck{.problem = BakeTextureProblem::WrongClass};
    }

    return BakeTextureCheck{.problem = isRenderTarget ? BakeTextureProblem::RenderTarget
                                                      : BakeTextureProblem::None};
}

BakeTextureCheck CheckBakeTextureSource(material::IrTextureKind slot,
                                        const BakeTextureSource& source) noexcept {
    if (source.failure.failed) {
        return BakeTextureCheck{.problem = source.failure.missing ? BakeTextureProblem::NoData
                                                                  : BakeTextureProblem::CannotBuild,
                                .cause = source.failure.cause};
    }

    // 쿠킹 데이터의 차원이 클래스와 다르면(손상된 에셋) 표본할 수 없다.
    if (source.kind != slot) {
        return BakeTextureCheck{.problem = BakeTextureProblem::CannotBuild,
                                .cause = AssetDiagnosticCode::TypeMismatch};
    }

    return BakeTextureCheck{};
}

} // namespace rocks::bake_texture
