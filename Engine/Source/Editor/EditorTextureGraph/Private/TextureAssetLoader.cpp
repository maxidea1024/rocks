#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureAssetLoader.h"

#include "EditorTextureGraphLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorMaterial/MaterialBakery.h>
#include <NodeGraph/GraphClone.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureGraph/TextureGraph.generated.h>
#include <TextureGraph/TextureGraph.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks::editor {

namespace {

using texturegraph::TextureImage;

// 미리보기가 머티리얼을 굽는 한 변이다. 큰 미리보기의 긴 변과 같다.
constexpr uint32 MaterialPreviewTexels = 512;
// 구울 수 있는 가장 긴 변이다. 이보다 큰 출력은 구운 그림을 늘려 쓴다.
constexpr uint32 MaxMaterialTexels = 4096;

// 머티리얼 결과 노드의 핀 이름이다. 색인은 TextureMaterialAttribute의 값이다.
constexpr StringView MaterialAttributeNames[] = {
    "BaseColor",     "Metallic", "Specular",    "Roughness",  "Normal",  "AmbientOcclusion",
    "EmissiveColor", "Opacity",  "OpacityMask", "Anisotropy", "Tangent", "SubsurfaceColor"};
static_assert(sizeof(MaterialAttributeNames) / sizeof(MaterialAttributeNames[0]) ==
                  texturegraph::TextureMaterialAttributeCount,
              "every material attribute needs a pin name");

Result<void> CopyTexels(const TextureImage& from, TextureImage& out) noexcept {
    if (from.IsConstant()) {
        return out.TrySetConstant(from.At(0, 0));
    }

    if (auto sized = out.TryAllocate(from.Width(), from.Height()); !sized) {
        return sized;
    }

    for (uint32 y = 0; y < from.Height(); ++y) {
        for (uint32 x = 0; x < from.Width(); ++x) {
            out.At(x, y) = from.At(x, y);
        }
    }

    return Result<void>::Success();
}

// 화소 넷의 평균으로 반을 줄인다. 홀수 크기는 마지막 줄을 버린다.
Result<void> HalveImage(Allocator& allocator, TextureImage& image) noexcept {
    const uint32 width = math::Max(image.Width() / 2, 1u);
    const uint32 height = math::Max(image.Height() / 2, 1u);
    TextureImage half(allocator);
    if (auto sized = half.TryAllocate(width, height); !sized) {
        return sized;
    }

    for (uint32 y = 0; y < height; ++y) {
        const uint32 bottom = math::Min(y * 2 + 1, image.Height() - 1);
        const uint32 top = math::Min(y * 2, bottom);
        for (uint32 x = 0; x < width; ++x) {
            const uint32 right = math::Min(x * 2 + 1, image.Width() - 1);
            const uint32 left = math::Min(x * 2, right);
            half.At(x, y) = (image.At(left, top) + image.At(right, top) + image.At(left, bottom) +
                             image.At(right, bottom)) *
                            0.25f;
        }
    }

    image = Move(half);
    return Result<void>::Success();
}

} // namespace

TextureAssetLoader::TextureAssetLoader(Allocator& allocator, EditorPackageSet& packages,
                                       uint32 maxSize, MaterialBakery* bakery) noexcept
    : allocator_(allocator), packages_(packages), maxSize_(maxSize), bakery_(bakery),
      bakedColors_(allocator), entries_(allocator), graphs_(allocator) {
}

uint64 TextureAssetLoader::GenerationOf(AssetId asset) const noexcept {
    const EditorPackageInfo* package = packages_.Find(asset);
    return package != nullptr ? package->generation + 1 : 0;
}

bool TextureAssetLoader::DropChanged() noexcept {
    const AssetIndex* index = packages_.Index();
    const uint64 revision = index != nullptr ? index->Revision() : 0;
    const bool indexChanged = revision != indexRevision_;
    indexRevision_ = revision;
    const uint64 bakeryRevision = bakery_ != nullptr ? bakery_->Revision() : 0;
    bool dropped = bakeryRevision != bakeryRevision_;
    bakeryRevision_ = bakeryRevision;
    for (usize at = entries_.Size(); at > 0; --at) {
        const Entry& entry = entries_[at - 1];
        if (indexChanged || entry.generation != GenerationOf(entry.asset)) {
            dropped = true;
            (void)entries_.TryRemoveAt(at - 1);
        }
    }

    for (usize at = graphs_.Size(); at > 0; --at) {
        const GraphEntry& entry = *graphs_[at - 1];
        if (indexChanged || entry.generation != GenerationOf(entry.asset)) {
            dropped = true;
            (void)graphs_.TryRemoveAt(at - 1);
        }
    }

    return dropped;
}

void TextureAssetLoader::Clear() noexcept {
    entries_.Clear();
    graphs_.Clear();
}

template <typename ReadOpened>
Result<void> TextureAssetLoader::WithOpened(AssetId asset, const ReadOpened& readOpened) noexcept {
    if (packages_.Find(asset) != nullptr) {
        return readOpened();
    }

    Array<AssetId> before(allocator_);
    if (auto collected = packages_.CollectOpen(before); !collected) {
        return collected;
    }

    const auto opened = packages_.Open(asset);
    Result<void> read = opened ? readOpened() : Result<void>::Failure(opened.Error());

    if (auto closed = packages_.CloseTemporary(before.View()); !closed) {
        Log::Warning(LogEditorTextureGraph,
                     "The asset {Asset} could not be closed after it was read ({Error})", asset,
                     ErrorCodeName(closed.Error()));
    }

    return read;
}

Result<void> TextureAssetLoader::LoadTexture(AssetId texture, TextureImage& out) noexcept {
    for (const Entry& entry : entries_) {
        if (entry.asset == texture) {
            return CopyTexels(entry.image, out);
        }
    }

    Entry entry(allocator_);
    entry.asset = texture;
    entry.generation = GenerationOf(texture);
    if (Result<void> read =
            WithOpened(texture, [&]() noexcept { return ReadOpened(texture, entry.image); });
        !read) {
        Log::Warning(LogEditorTextureGraph,
                     "The texture {Asset} of a texture graph could not be read ({Error})", texture,
                     ErrorCodeName(read.Error()));
        return read;
    }

    while (maxSize_ != 0 && math::Max(entry.image.Width(), entry.image.Height()) > maxSize_) {
        if (auto halved = HalveImage(allocator_, entry.image); !halved) {
            return halved;
        }
    }

    if (auto copied = CopyTexels(entry.image, out); !copied) {
        return copied;
    }

    return entries_.TryPushBack(Move(entry));
}

Result<void> TextureAssetLoader::LoadMaterial(const texturegraph::TextureMaterialRequest& request,
                                              TextureImage& out) noexcept {
    const auto attribute = static_cast<usize>(request.attribute);
    if (bakery_ == nullptr || attribute >= texturegraph::TextureMaterialAttributeCount) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const MaterialBakeRequest bake{
        .asset = request.asset,
        .attribute = request.isFunction ? StringView() : MaterialAttributeNames[attribute],
        .output = request.output,
        .width =
            maxSize_ != 0 ? MaterialPreviewTexels : math::Min(request.width, MaxMaterialTexels),
        .height =
            maxSize_ != 0 ? MaterialPreviewTexels : math::Min(request.height, MaxMaterialTexels)};
    if (auto baked = bakery_->Bake(bake, bakedColors_); !baked) {
        return baked;
    }

    if (bakedColors_.Size() != static_cast<usize>(bake.width) * bake.height) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto sized = out.TryAllocate(bake.width, bake.height); !sized) {
        return sized;
    }

    for (uint32 y = 0; y < bake.height; ++y) {
        for (uint32 x = 0; x < bake.width; ++x) {
            out.At(x, y) = bakedColors_[static_cast<usize>(y) * bake.width + x];
        }
    }

    return Result<void>::Success();
}

StringView TextureAssetLoader::MaterialProblem() const noexcept {
    return bakery_ != nullptr ? bakery_->Problem() : StringView();
}

Result<const nodegraph::GraphDocument*> TextureAssetLoader::LoadGraph(AssetId graph) noexcept {
    using Loaded = Result<const nodegraph::GraphDocument*>;
    for (const UniquePtr<GraphEntry>& entry : graphs_) {
        if (entry->asset == graph) {
            return Loaded::Success(&entry->document);
        }
    }

    auto entry = UniquePtr<GraphEntry>::TryMake(allocator_, allocator_);
    if (!entry) {
        return Loaded::Failure(entry.Error());
    }

    GraphEntry& added = *entry.Value();
    added.asset = graph;
    added.generation = GenerationOf(graph);
    if (const Result<void> read =
            WithOpened(graph, [&]() noexcept { return ReadGraph(graph, added.document); });
        !read) {
        Log::Warning(LogEditorTextureGraph,
                     "The texture graph {Asset} of a texture graph could not be read ({Error})",
                     graph, ErrorCodeName(read.Error()));
        return Loaded::Failure(read.Error());
    }

    if (auto kept = graphs_.TryPushBack(Move(entry.Value())); !kept) {
        return Loaded::Failure(kept.Error());
    }

    return Loaded::Success(&added.document);
}

Result<void> TextureAssetLoader::ReadGraph(AssetId asset, nodegraph::GraphDocument& out) noexcept {
    const EditorPackageInfo& package = *packages_.Find(asset);
    ObjectRegistry& objects = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    auto object = objects.FindChild(access, package.package, "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto borrowed = objects.Resolve<TextureGraph>(access, object.Value());
    if (!borrowed) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto value = borrowed.Value().Get();
    return value ? nodegraph::CloneGraphDocument(value.Value()->document, out)
                 : Result<void>::Failure(value.Error());
}

Result<void> TextureAssetLoader::ReadOpened(AssetId asset, TextureImage& out) noexcept {
    const EditorPackageInfo& package = *packages_.Find(asset);
    ObjectRegistry& objects = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    auto object = objects.FindChild(access, package.package, "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto borrowed = objects.Resolve<Texture2D>(access, object.Value());
    if (!borrowed) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const Texture2D& texture = *value.Value();
    if (package.store == nullptr || texture.source.format == TextureSourceFormat::Invalid) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto bytes = package.store->Read(texture.source.bulk);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<LinearColor> texels(allocator_);
    if (auto decoded = DecodeTextureSourceLinear(
            allocator_, texture.source, TextureSourceGammaOf(texture), bytes.Value(), texels);
        !decoded) {
        return decoded;
    }

    const uint32 width = texture.source.sizeX;
    const uint32 height = texture.source.sizeY;
    if (texels.Size() < static_cast<usize>(width) * height) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto sized = out.TryAllocate(width, height); !sized) {
        return sized;
    }

    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            out.At(x, y) = texels[static_cast<usize>(y) * width + x];
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
