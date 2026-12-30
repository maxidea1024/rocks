#include <MaterialSchema/MaterialTextureFit.h>
#include <TestSupport/Test.h>

// 머티리얼 텍스처 종류와 텍스처 차원의 짝 시험이다(Docs/Design/Renderer 21.13.1절).
using namespace rocks;
using namespace rocks::material;
namespace material_texture_fit_tests_file {

namespace {

using graphics::TextureDimension;

constexpr TextureDimension Dimensions[] = {
    TextureDimension::Texture2D, TextureDimension::Texture2DArray, TextureDimension::Texture3D,
    TextureDimension::TextureCube, TextureDimension::TextureCubeArray};

// 종류 하나가 받는 차원이 wanted 하나뿐인가다.
bool FitsOnly(MaterialTextureKind kind, TextureDimension wanted) noexcept {
    bool same = true;
    for (TextureDimension dimension : Dimensions) {
        same = same && MaterialTextureFits(kind, dimension) == (dimension == wanted);
    }

    return same;
}

bool FitsNothing(MaterialTextureKind kind) noexcept {
    bool none = true;
    for (TextureDimension dimension : Dimensions) {
        none = none && !MaterialTextureFits(kind, dimension);
    }

    return none;
}

} // namespace

TEST(MaterialTextureFit_KindAcceptsItsOwnDimensionOnly) {
    CHECK(FitsOnly(MaterialTextureKind::Texture2D, TextureDimension::Texture2D));
    CHECK(FitsOnly(MaterialTextureKind::External, TextureDimension::Texture2D));
    CHECK(FitsOnly(MaterialTextureKind::Texture2DArray, TextureDimension::Texture2DArray));
    CHECK(FitsOnly(MaterialTextureKind::Texture3D, TextureDimension::Texture3D));
    CHECK(FitsOnly(MaterialTextureKind::TextureCube, TextureDimension::TextureCube));
    CHECK(FitsOnly(MaterialTextureKind::TextureCubeArray, TextureDimension::TextureCubeArray));
}

// SVT와 가상 텍스처 자리는 텍스처 하나가 아니라 page table과 tile(layer)을 따로 묶는다.
TEST(MaterialTextureFit_BundledAndUnknownKindsAcceptNothing) {
    CHECK(FitsNothing(MaterialTextureKind::SparseVolumeTexture));
    CHECK(FitsNothing(MaterialTextureKind::RuntimeVirtualTexture));
    CHECK(FitsNothing(MaterialTextureKind::None));
}

} // namespace material_texture_fit_tests_file
