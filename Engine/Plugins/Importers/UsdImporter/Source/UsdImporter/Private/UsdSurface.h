#pragma once

#include "UsdMeshReader.h"
#include <Core/Math/Vector2.h>

namespace rocks::mesh_import::usd_reader {

struct UvSet {
    explicit UvSet(Allocator& allocator) noexcept : values(allocator), indices(allocator) {
    }
    StringView name;
    StringView interpolation = "constant";
    Array<Vec2> values;
    Array<uint32> indices;
};

struct FaceSubset {
    explicit FaceSubset(Allocator& allocator) noexcept : faces(allocator) {
    }
    StringView material;
    Array<uint32> faces;
};

struct ShaderValue {
    StringView name;
    StringView text;
    float numbers[4]{};
    uint32 components = 0;
};

struct Shader {
    explicit Shader(Allocator& allocator) noexcept : attributes(allocator) {
    }
    StringView name;
    Array<ShaderValue> attributes;
};

struct BoundMaterial {
    explicit BoundMaterial(Allocator& allocator) noexcept
        : path(allocator), attributes(allocator), shaders(allocator) {
    }
    String path;
    StringView name;
    Array<ShaderValue> attributes;
    Array<Shader> shaders;
};

struct SurfaceLayer {
    explicit SurfaceLayer(Allocator& allocator) noexcept
        : uvs(allocator), subsets(allocator), materials(allocator), groups(allocator) {
    }
    StringView binding;
    bool doubleSided = false;
    bool requiresPartition = false;
    Array<UvSet> uvs;
    Array<FaceSubset> subsets;
    Array<BoundMaterial> materials;
    Array<uint32> groups;
};

class Tokens;
struct Layer;
Result<void> ReadSurfaceSchemas(Tokens& tokens) noexcept;
Result<void> ReadMaterialBody(Tokens& tokens, BoundMaterial& material) noexcept;
Result<void> ReadFaceSubset(Tokens& tokens, SurfaceLayer& surface) noexcept;
Result<void> ReadUv(Tokens& tokens, SurfaceLayer& surface, StringView type,
                    StringView name) noexcept;
// 재질의 UsdUVTexture가 가리키는 그림 경로를 처음 나온 순서로 한 번씩 모은다(`image:<번호>` 역할의
// 번호다).
Result<void> CollectImages(const SurfaceLayer& surface, Array<StringView>& images) noexcept;
Result<void> CreateFaceMaterials(Layer& layer, Span<const AssetImportSource> sources,
                                 InterchangeMesh& mesh) noexcept;
Result<void> ReadInterpolation(Tokens& tokens, StringView& mode) noexcept;
Result<void> SetCornerNormals(const Layer& layer, InterchangeMesh& mesh) noexcept;
Result<void> SetCornerUvs(const Layer& layer, InterchangeMesh& mesh) noexcept;

} // namespace rocks::mesh_import::usd_reader
