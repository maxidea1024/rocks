#pragma once

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Types.h>
#include <MaterialCompiler/MaterialIrType.h>

// 머티리얼 텍스처 slot이 그 텍스처를 읽을 수 있는지 가른다(Docs/Design/Ignis 14.9.4절). 클래스를
// 먼저 보고, 통과하면 텍스처를 검사해(DescribeBakeTexture) 그 결과를 본다.
//
// 사용 예:
//   auto check = CheckBakeTextureClass(slot.kind, kind, isRenderTarget);
//   if (check.IsUsable()) {
//       DescribeBakeTexture(allocator, packages, profile, texture, source);
//       check = CheckBakeTextureSource(slot.kind, source);
//   }
namespace rocks::bake_texture {

struct BakeTextureSource;

enum class BakeTextureProblem : uint8 {
    None = 0,
    // slot과 종류가 다른 텍스처다.
    WrongClass = 1,
    // 실행 중에 그리는 텍스처라 구울 내용이 없다.
    RenderTarget = 2,
    // 원본도 쿠킹 데이터도 없다.
    NoData = 3,
    // 읽거나 빌드할 수 없다. 까닭은 cause다.
    CannotBuild = 4
};

struct BakeTextureCheck {
    BakeTextureProblem problem = BakeTextureProblem::None;
    AssetDiagnosticCode cause = AssetDiagnosticCode::None;

    bool IsUsable() const noexcept {
        return problem == BakeTextureProblem::None;
    }
};

// kind는 텍스처 클래스의 종류(MaterialTextureKindOf)다. 머티리얼이 읽지 못하는 클래스면 None이다.
ROCKS_IGNIS_API BakeTextureCheck CheckBakeTextureClass(material::IrTextureKind slot,
                                                       material::IrTextureKind kind,
                                                       bool isRenderTarget) noexcept;

ROCKS_IGNIS_API BakeTextureCheck CheckBakeTextureSource(material::IrTextureKind slot,
                                                        const BakeTextureSource& source) noexcept;

} // namespace rocks::bake_texture
