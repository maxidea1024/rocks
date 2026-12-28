#include "BakeOutputWriter.h"

#include "../IgnisAllocator.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakedLightmapImages.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Lightmap/BakedAllocationLayers.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/File.h>

namespace rocks::bake_session {

namespace BakeOutputWriter_cpp {

namespace {

constexpr StringView LightmapsFileName = "lightmaps.json";
constexpr uint64 LightmapsFormatVersion = 1;

struct LayerName {
    uint32 layer;
    StringView name;
};

constexpr LayerName LayerNames[] = {
    {ignis::BakedHighQualityLayer, "highQuality"},
    {ignis::BakedLowQualityLayer, "lowQuality"},
    {ignis::BakedSkyOcclusionLayer, "skyOcclusion"},
    {ignis::BakedShadowLayers, "staticShadow"},
};

// 첫 오류를 기억하는 JSON 쓰기다. 오류 뒤의 호출은 아무것도 하지 않는다.
class ResultWriter {
public:
    explicit ResultWriter(StringBuilderBase& out) noexcept : writer_(out) {
    }

    ErrorCode Error() const noexcept {
        return error_;
    }

    void BeginObject() noexcept {
        Check(writer_.BeginObject());
    }

    void EndObject() noexcept {
        Check(writer_.EndObject());
    }

    void BeginArray(StringView key) noexcept {
        Check(writer_.Key(key));
        Check(writer_.BeginArray());
    }

    void EndArray() noexcept {
        Check(writer_.EndArray());
    }

    void Number(StringView key, uint64 value) noexcept {
        Check(writer_.Key(key));
        Check(writer_.UInt64(value));
    }

    void Bool(StringView key, bool value) noexcept {
        Check(writer_.Key(key));
        Check(writer_.Bool(value));
    }

    void Text(StringView key, StringView value) noexcept {
        Check(writer_.Key(key));
        Check(writer_.String(value));
    }

    void Hash(StringView key, const ContentHash& value) noexcept {
        char text[ContentHash::HexBytes + 1];
        value.ToHex(text);
        Text(key, text);
    }

    void Vector(StringView key, const Vec4& value) noexcept {
        BeginArray(key);
        for (const float component : {value.x, value.y, value.z, value.w}) {
            Check(writer_.Float(component));
        }

        EndArray();
    }

    void Vectors(StringView key, Span<const Vec4> values) noexcept {
        BeginArray(key);
        for (const Vec4& value : values) {
            for (const float component : {value.x, value.y, value.z, value.w}) {
                Check(writer_.Float(component));
            }
        }

        EndArray();
    }

    // 키는 64 bit 값 둘이라 정밀도를 잃지 않게 따로 쓴다.
    void Key(const LightBakeKey& key) noexcept {
        Number("keyHigh", key.high);
        Number("keyLow", key.low);
    }

    void Layers(uint32 layers) noexcept {
        BeginArray("layers");
        for (const LayerName& layer : LayerNames) {
            if ((layers & layer.layer) != 0) {
                Check(writer_.String(layer.name));
            }
        }

        EndArray();
    }

    void Finish() noexcept {
        Check(writer_.Finish());
    }

private:
    void Check(Result<void> written) noexcept {
        if (!written && error_ == ErrorCode::None) {
            error_ = written.Error();
        }
    }

    JsonWriter writer_;
    ErrorCode error_ = ErrorCode::None;
};

void WriteAtlases(ResultWriter& writer, const BakeExtractResult& extracted,
                  Span<const BakedLightmapAtlas> atlases) noexcept {
    writer.BeginArray("atlases");
    for (const BakedLightmapAtlas& atlas : atlases) {
        const Guid level = extracted.publishLevels[atlas.level].value;
        writer.BeginObject();
        writer.Number("levelHigh", level.high);
        writer.Number("levelLow", level.low);
        writer.Number("width", atlas.size.width);
        writer.Number("height", atlas.size.height);
        writer.Layers(atlas.size.layers);
        writer.EndObject();
    }

    writer.EndArray();
}

void WriteAllocations(ResultWriter& writer, const BakeScene& scene,
                      Span<const BakedLightmapEntry> entries) noexcept {
    writer.BeginArray("allocations");
    for (usize index = 0; index < entries.Size(); ++index) {
        const BakedLightmapEntry& entry = entries[index];
        const BakeInstance& instance = scene.instances[scene.allocations[index].instance];
        writer.BeginObject();
        writer.Key(instance.key);
        writer.Number("lod", instance.lod);
        writer.Bool("hasLightmap", entry.atlas != ignis::BakeNoIndex);
        if (entry.atlas != ignis::BakeNoIndex) {
            writer.Number("atlas", entry.atlas);
            writer.Layers(entry.layers);
            writer.Vector("coordinateScaleBias", entry.coordinateScaleBias);
            writer.Vectors("scaleVectors", Span<const Vec4>(entry.quantization.scaleVectors));
            writer.Vectors("addVectors", Span<const Vec4>(entry.quantization.addVectors));
            writer.Vector("invUniformPenumbraSize", entry.invUniformPenumbraSize);
        }

        writer.EndObject();
    }

    writer.EndArray();
}

void WriteLights(ResultWriter& writer, const BakeScene& scene) noexcept {
    writer.BeginArray("lights");
    for (usize light = 0; light < scene.lights.Size(); ++light) {
        const int32 channel = scene.shadowChannels[light];
        writer.BeginObject();
        writer.Key(scene.lights[light].key);
        writer.Bool("hasShadowChannel", channel >= 0);
        if (channel >= 0) {
            writer.Number("shadowChannel", static_cast<uint64>(channel));
        }

        writer.EndObject();
    }

    writer.EndArray();
}

} // namespace

} // namespace BakeOutputWriter_cpp

BakeOutputWriter::BakeOutputWriter() noexcept : directory_(detail::IgnisAllocator()) {
}

Result<void> BakeOutputWriter::Open(StringView directory) noexcept {
    using namespace BakeOutputWriter_cpp;
    if (auto copied = directory_.TryAssign(directory); !copied) {
        return copied;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    const platform::FileStatus made =
        platform::MakeDirectoryTree(files, directory.Data(), directory.ByteCount());
    if (!made) {
        return Result<void>::Failure(FileErrorCode(made));
    }

    // 도중에 멈춘 결과를 온전한 것으로 읽지 않게 한다. 볼륨은 이번 결과에 없을 수 있다.
    const StringView stale[] = {LightmapsFileName, ignis::BakeVolumeFileName};
    for (const StringView name : stale) {
        auto path = TryFormat(detail::IgnisAllocator(), "{}/{}", directory, name);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        const platform::FileStatus deleted =
            files.Delete(path.Value().View().Data(), path.Value().View().ByteCount());
        if (!deleted && deleted.code != platform::FileCode::NotFound) {
            return Result<void>::Failure(FileErrorCode(deleted));
        }
    }

    return Result<void>::Success();
}

Result<void> BakeOutputWriter::AddAtlas(const BakedLightmapImages& images) noexcept {
    struct Kind {
        StringView name;
        const Array<uint8>& bytes;
    };

    const Kind kinds[] = {
        {"HighQuality", images.images.hqCoefficients},
        {"LowQuality", images.images.lqCoefficients},
        {"SkyOcclusion", images.images.skyOcclusion},
        {"StaticShadow", images.images.staticShadow},
    };
    for (const Kind& kind : kinds) {
        if (kind.bytes.IsEmpty()) {
            continue;
        }

        auto name = TryFormat(detail::IgnisAllocator(), "Atlas{}_{}.bin", images.atlas, kind.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto written = Write(name.Value().View(), kind.bytes.View()); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> BakeOutputWriter::Finish(const BakeExtractResult& extracted,
                                      const ignis::BakeResultFile& result,
                                      StringView bakedDirectory,
                                      Span<const BakedLightmapAtlas> atlases,
                                      Span<const BakedLightmapEntry> entries) noexcept {
    using namespace BakeOutputWriter_cpp;
    Allocator& allocator = detail::IgnisAllocator();
    const bool isDisabled = extracted.status == BakeExtractStatus::Disabled;
    if (!isDisabled) {
        Array<uint8> bytes(allocator);
        if (auto packed = ignis::WriteBakeResultFile(result, bytes); !packed) {
            return packed;
        }

        if (auto written = Write(ignis::BakeResultFileName, bytes.View()); !written) {
            return written;
        }

        if (result.volume.HasValue()) {
            if (auto copied = CopyVolume(result.volume.Value(), bakedDirectory); !copied) {
                return copied;
            }
        }
    }

    StringBuilder text(allocator);
    ResultWriter writer(text);
    writer.BeginObject();
    writer.Number("version", LightmapsFormatVersion);
    writer.Bool("isPrecomputedLightingDisabled", isDisabled);
    if (!isDisabled) {
        writer.Hash("sceneRevision", result.sceneRevision);
        writer.Hash("checksum", result.checksum);
        writer.Text("denoiser", result.denoiser.View());
        if (result.volume.HasValue()) {
            writer.Text("volume", ignis::BakeVolumeFileName);
            writer.Hash("volumeHash", result.volume.Value());
        }

        WriteAtlases(writer, extracted, atlases);
        WriteAllocations(writer, extracted.scene, entries);
        WriteLights(writer, extracted.scene);
    }

    writer.EndObject();
    writer.Finish();
    if (writer.Error() != ErrorCode::None) {
        return Result<void>::Failure(writer.Error());
    }

    const StringView view = text.View();
    return Write(LightmapsFileName,
                 Span<const uint8>(reinterpret_cast<const uint8*>(view.Data()), view.ByteCount()));
}

Result<void> BakeOutputWriter::CopyVolume(const ContentHash& hash,
                                          StringView bakedDirectory) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    auto path = TryFormat(allocator, "{}/{}/{}", bakedDirectory, ignis::BakeAllocationFolderName,
                          ignis::BakeVolumeFileName);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    Array<uint8> bytes(allocator);
    bool isFound = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(),
                                  NumericLimits<int64>::Max(), bytes, isFound);
        !read) {
        return read;
    }

    auto tail = ignis::ReadBakeUnitFileHash(bytes.View());
    if (!isFound || !tail || tail.Value() != hash) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Write(ignis::BakeVolumeFileName, bytes.View());
}

Result<void> BakeOutputWriter::Write(StringView name, Span<const uint8> bytes) noexcept {
    auto written = WriteFileAtomically(platform::PhysicalFileSystem(), detail::IgnisAllocator(),
                                       directory_.View(), name, bytes);
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

} // namespace rocks::bake_session
