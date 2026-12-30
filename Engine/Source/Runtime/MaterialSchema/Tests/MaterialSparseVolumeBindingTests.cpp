#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <MaterialSchema/MaterialTextureSlot.h>
#include <TestSupport/Test.h>

// SVT4a 시험이다(Docs/Design/Renderer 48.10절 2): SVT slot 자원 이름(접미 여섯·번호 자리수·접미
// 없는 판), SparseVolumeTexture 종류(7) 검증 — texture 번호는 sparseVolumeTextures 표 안, 종류 9
// 거부. 런타임 가상 텍스처 slot(종류 8)의 이름과 검증도 본다(Docs/Design/VirtualTexture 7.2절).
using namespace rocks;
using namespace rocks::material;

namespace rocks::material_sparse_volume_binding_tests_file {

// 텍스처 slot 하나(texture 번호 reference)만 가진 artifact다. read는 그 slot의 표본 항목이다.
bool ValidateOneSlot(Allocator& allocator, MaterialTextureKind kind, uint32 reference,
                     const MaterialArtifactTables& tables,
                     MaterialTextureSampleKind read) noexcept {
    MaterialArtifact artifact(allocator);
    MaterialTextureSlot slot;
    slot.kind = kind;
    slot.texture = reference;
    MaterialTextureSample sample;
    sample.kind = read;
    if (!artifact.textures.TryPushBack(slot) || !artifact.textureSamples.TryPushBack(sample)) {
        return false;
    }

    return ValidateMaterialArtifact(artifact, tables).IsOk();
}

bool ValidateOneSlot(Allocator& allocator, MaterialTextureKind kind, uint32 reference,
                     const MaterialArtifactTables& tables) noexcept {
    return ValidateOneSlot(allocator, kind, reference, tables,
                           ReadsReferencedTextures(kind) ? MaterialTextureSampleKind::Unmeasured
                                                         : MaterialTextureSampleKind::NotSampled);
}

} // namespace rocks::material_sparse_volume_binding_tests_file

using namespace rocks::material_sparse_volume_binding_tests_file;

TEST(MaterialSparseVolumeBinding_Names) {
    char name[MaterialTextureNameBytes];
    CHECK(MaterialTextureName(0, name) == StringView("MaterialTexture0"));
    CHECK(MaterialTextureName(12, SparseVolumeTileASuffix, name) ==
          StringView("MaterialTexture12TileA"));
    CHECK(MaterialTextureName(3, SparseVolumeTileBSuffix, name) ==
          StringView("MaterialTexture3TileB"));
    CHECK(MaterialTextureName(12, SparseVolumeTileASamplerSuffix, name) ==
          StringView("MaterialTexture12TileASampler"));
    // 가장 긴 번호·접미도 잘리지 않는다.
    CHECK(MaterialTextureName(4294967295u, SparseVolumeTileBSamplerSuffix, name) ==
          StringView("MaterialTexture4294967295TileBSampler"));
    CHECK(MaterialTextureName(7, MaterialSamplerSuffix, name) ==
          StringView("MaterialTexture7Sampler"));
    // tile 샘플러는 텍스처마다 하나다. 가장 긴 이름도 잘리지 않는다.
    CHECK(MaterialTextureName(2, SparseVolumeTileASamplerSuffix, name) ==
          StringView("MaterialTexture2TileASampler"));
    CHECK(MaterialTextureName(4294967295u, SparseVolumeTileBSamplerSuffix, name) ==
          StringView("MaterialTexture4294967295TileBSampler"));
    CHECK(MaterialTextureName(4294967295u, SparseVolumeUniformsSuffix, name) ==
          StringView("MaterialTexture4294967295Uniforms"));
    // 이름은 NUL로 끝난다(장치 binding 조회가 C 문자열로 읽는 자리가 있다).
    CHECK(name[MaterialTextureName(5, SparseVolumePacked1Suffix, name).ByteCount()] == '\0');
    CHECK(MaterialTextureName(5, SparseVolumePacked0Suffix, name) ==
          StringView("MaterialTexture5Packed0"));
}

TEST(MaterialSparseVolumeBinding_SlotValidation) {
    SystemAllocator allocator;
    MaterialArtifactTables tables;
    tables.textures = 0;
    tables.sparseVolumeTextures = 2;
    // SVT slot은 sparseVolumeTextures 번호 공간이다(텍스처 표가 비어도 된다).
    CHECK(ValidateOneSlot(allocator, MaterialTextureKind::SparseVolumeTexture, 1, tables));
    // SVT는 상주를 따로 관리하므로 텍스처 스트리밍이 세지 않는다.
    CHECK(!ValidateOneSlot(allocator, MaterialTextureKind::SparseVolumeTexture, 1, tables,
                           MaterialTextureSampleKind::Unmeasured));
    CHECK(!ValidateOneSlot(allocator, MaterialTextureKind::SparseVolumeTexture, 1, tables,
                           MaterialTextureSampleKind::Measured));
    CHECK(!ValidateOneSlot(allocator, MaterialTextureKind::SparseVolumeTexture, 2, tables));
    // 일반 텍스처 slot은 텍스처 표를 본다.
    CHECK(!ValidateOneSlot(allocator, MaterialTextureKind::Texture3D, 0, tables));
    tables.textures = 1;
    tables.sparseVolumeTextures = 0;
    CHECK(ValidateOneSlot(allocator, MaterialTextureKind::Texture3D, 0, tables));
    CHECK(!ValidateOneSlot(allocator, MaterialTextureKind::SparseVolumeTexture, 0, tables));
    // 종류 범위 밖(9)은 손상이다.
    tables.sparseVolumeTextures = 1;
    tables.virtualTextures = 1;
    CHECK(!ValidateOneSlot(allocator, static_cast<MaterialTextureKind>(9), 0, tables));
}

TEST(MaterialVirtualTextureBinding_Names) {
    char name[MaterialTextureNameBytes];
    CHECK(MaterialTextureName(3, VirtualTextureLayerSuffixes[2], name) ==
          StringView("MaterialTexture3Layer2"));
    CHECK(MaterialTextureName(3, VirtualTextureUniformsSuffix, name) ==
          StringView("MaterialTexture3Uniforms"));
    // 가장 긴 번호도 잘리지 않는다.
    CHECK(MaterialTextureName(4294967295u, VirtualTextureConstantsSuffix, name) ==
          StringView("MaterialTexture4294967295Constants"));
}

TEST(MaterialVirtualTextureBinding_SlotValidation) {
    SystemAllocator allocator;
    MaterialArtifactTables tables;
    tables.textures = 3;
    tables.sparseVolumeTextures = 3;
    tables.virtualTextures = 2;
    // 가상 텍스처 slot은 virtualTextures 번호 공간이다.
    CHECK(ValidateOneSlot(allocator, MaterialTextureKind::RuntimeVirtualTexture, 1, tables));
    CHECK(!ValidateOneSlot(allocator, MaterialTextureKind::RuntimeVirtualTexture, 2, tables));
    CHECK(ValidateOneSlot(allocator, MaterialTextureKind::Texture2D, 2, tables));
    // 텍스처 스트리밍이 세지 않는다. 번호가 다른 표의 것이라 남의 텍스처를 세게 된다.
    for (const MaterialTextureSampleKind sample :
         {MaterialTextureSampleKind::Unmeasured, MaterialTextureSampleKind::Measured}) {
        CHECK(!ValidateOneSlot(allocator, MaterialTextureKind::RuntimeVirtualTexture, 1, tables,
                               sample));
    }

    // 내용 종류는 열거 범위 안이다.
    constexpr VirtualTextureContent Outside = static_cast<VirtualTextureContent>(8);
    for (VirtualTextureContent content : {VirtualTextureContent::Displacement, Outside}) {
        MaterialArtifact artifact(allocator);
        MaterialTextureSlot slot;
        slot.kind = MaterialTextureKind::RuntimeVirtualTexture;
        slot.texture = 0;
        slot.virtualTextureContent = content;
        MaterialTextureSample sample;
        sample.kind = MaterialTextureSampleKind::NotSampled;
        REQUIRE(
            (artifact.textures.TryPushBack(slot) && artifact.textureSamples.TryPushBack(sample)));
        CHECK(ValidateMaterialArtifact(artifact, tables).IsOk() == (content != Outside));
    }
}
