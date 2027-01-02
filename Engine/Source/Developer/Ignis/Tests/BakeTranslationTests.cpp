// 굽기 번역의 대상과 텍스처 검사의 시험이다(Docs/Design/Ignis 14.9.1·14.9.4·14.9.12절 — CPU 단독).
#include "../Private/Material/BakeMaterialTarget.h"
#include "../Private/Texture/BakeTextureSource.h"
#include "../Private/Texture/CheckBakeTexture.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_translation_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_texture;
using material::IrTextureKind;

// 표면만 라이트맵 굽기 갈래이고 HLOD만 대용 메시 굽기 갈래다.
TEST(BakeTranslation_TargetPerUse) {
    const struct {
        BakeMaterialUse use;
        bool lightBake;
        bool proxyBake;
    } cases[] = {{BakeMaterialUse::Surface, true, false},
                 {BakeMaterialUse::Cloud, false, false},
                 {BakeMaterialUse::Sky, false, false},
                 {BakeMaterialUse::Hlod, false, true}};
    for (const auto& item : cases) {
        const auto target =
            MakeBakeMaterialTarget(item.use, shader::ShaderFormatFacts{}, ShaderSettings{});
        CHECK(target.lightBake == item.lightBake);
        CHECK(target.proxyBake == item.proxyBake);
    }
}

// 클래스가 다른 텍스처와 실행 중에 그리는 텍스처는 구울 수 없다.
TEST(BakeTranslation_TextureClass) {
    constexpr IrTextureKind Slot = IrTextureKind::Texture2D;
    CHECK(CheckBakeTextureClass(Slot, Slot, false).IsUsable());
    CHECK(CheckBakeTextureClass(Slot, Slot, true).problem == BakeTextureProblem::RenderTarget);
    CHECK(CheckBakeTextureClass(Slot, IrTextureKind::TextureCube, true).problem ==
          BakeTextureProblem::WrongClass);
    CHECK(CheckBakeTextureClass(IrTextureKind::None, IrTextureKind::None, false).problem ==
          BakeTextureProblem::WrongClass);
}

// 검사 결과의 실패와 어긋난 차원을 가른다.
TEST(BakeTranslation_TextureSource) {
    SystemAllocator allocator;
    BakeTextureSource source(allocator);
    CHECK(CheckBakeTextureSource(IrTextureKind::Texture2D, source).IsUsable());
    const BakeTextureCheck mismatch = CheckBakeTextureSource(IrTextureKind::TextureCube, source);
    CHECK(mismatch.problem == BakeTextureProblem::CannotBuild);
    CHECK(mismatch.cause == AssetDiagnosticCode::TypeMismatch);

    source.failure.failed = true;
    source.failure.cause = AssetDiagnosticCode::MissingFile;
    const BakeTextureCheck failed = CheckBakeTextureSource(IrTextureKind::Texture2D, source);
    CHECK(failed.problem == BakeTextureProblem::CannotBuild);
    CHECK(failed.cause == AssetDiagnosticCode::MissingFile);
    source.failure.missing = true;
    CHECK(CheckBakeTextureSource(IrTextureKind::Texture2D, source).problem ==
          BakeTextureProblem::NoData);
}

} // namespace bake_translation_tests_file
