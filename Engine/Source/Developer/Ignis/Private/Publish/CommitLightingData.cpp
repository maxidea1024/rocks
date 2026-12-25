#include "CommitLightingData.h"

#include "../IgnisAllocator.h"
#include "../Lightmap/FindPublishLevel.h"
#include "FillLevelLightingValues.h"
#include "LevelLightingValues.h"
#include "PublishRecord.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakedVolumeParts.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <StaticLighting/LevelLightingData.generated.h>

namespace rocks::bake_publish {

namespace CommitLightingData_cpp {

namespace {

constexpr LogCategory LogIgnisPublish{"Ignis"};

// 열린 자료 하나를 고치고, 저장하지 못하면 되돌린다.
class DataEdit {
public:
    explicit DataEdit(const CommitLightingDesc& desc) noexcept
        : desc_(desc), packages_(desc.publish.assets->Packages()),
          oldState_(detail::IgnisAllocator()), textures_(detail::IgnisAllocator()),
          depthSamples_(detail::IgnisAllocator()), volumes_(detail::IgnisAllocator()) {
    }

    Result<void> Run() noexcept {
        if (auto opened = Open(); !opened) {
            return opened;
        }

        auto done = Edit();
        if (done) {
            // 이전 텍스처가 사라져 끊긴 참조는 모두 새 텍스처로 바꿨다.
            EditorSaveOptions options;
            options.dropUnresolved = true;
            done = packages_.Save(desc_.target.data, *desc_.publish.lock, options);
        }

        if (!done) {
            Restore();
        }

        return done;
    }

private:
    Result<void> Open() noexcept {
        const AssetId id = desc_.target.data;
        if (desc_.target.isNewData) {
            auto path = ParseLogicalPath(detail::IgnisAllocator(), desc_.target.dataPath.View());
            if (!path) {
                return Result<void>::Failure(path.Error());
            }

            auto created =
                packages_.Create(path.Value(), GeneratedType<LevelLightingData>::Id(), id);
            return created ? Result<void>::Success() : Result<void>::Failure(created.Error());
        }

        if (auto opened = packages_.Open(id); !opened) {
            return Result<void>::Failure(opened.Error());
        }

        const EditorPackageInfo& info = *packages_.Find(id);
        if (info.readOnly || info.writeProtected) {
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }

        wasDirty_ = info.dirty;
        return packages_.CopyImportState(id, oldState_);
    }

    Result<void> Edit() noexcept {
        if (auto listed = ListTextures(); !listed) {
            return listed;
        }

        if (auto staged = StageDepthMaps(); !staged) {
            return staged;
        }

        if (auto staged = StageVolumes(); !staged) {
            return staged;
        }

        const AssetId id = desc_.target.data;
        if (auto written = packages_.WriteSaveFields(id, &DataEdit::FillAndSwap, this); !written) {
            return written;
        }

        auto record = WriteLightingRecord(id, desc_.textures);
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        return packages_.SetImportRecord(id, record.Value().View(), AssetId{});
    }

    Result<void> ListTextures() noexcept {
        if (auto resized = textures_.TryResize(desc_.atlasCount); !resized) {
            return resized;
        }

        for (const SavedLightmapTexture& texture : desc_.textures) {
            auto package = packages_.Open(texture.id);
            if (!package) {
                return Result<void>::Failure(package.Error());
            }

            auto object = packages_.Registry().FindChild(packages_.Access(), package.Value(), "");
            if (!object) {
                return Result<void>::Failure(object.Error());
            }

            textures_[texture.atlas].textures[static_cast<uint32>(texture.kind)] = object.Value();
        }

        constexpr auto Required = static_cast<uint32>(LightmapTextureKind::HqCoefficients);
        for (const LightmapTextureHandles& atlas : textures_) {
            if (atlas.textures[Required].IsNull()) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        return Result<void>::Success();
    }

    Result<void> StageDepthMaps() noexcept {
        const Span<const ignis::BakeDepthMapUnitData> maps = desc_.publish.depthMaps;
        const BakeExtractResult& extracted = *desc_.publish.extracted;
        if (auto resized = depthSamples_.TryResize(maps.Size()); !resized) {
            return resized;
        }

        for (usize index = 0; index < maps.Size(); ++index) {
            const BakeTargetLevel& owner = extracted.lightLevels[maps[index].unit.light];
            if (FindPublishLevel(extracted, owner) != desc_.level) {
                continue;
            }

            const Array<uint16>& depths = maps[index].depths;
            Array<uint8> bytes(detail::IgnisAllocator());
            if (auto resized = bytes.TryResize(depths.Size() * sizeof(uint16)); !resized) {
                return resized;
            }

            platform::MemoryCopy(bytes.Data(), depths.Data(), bytes.Size());
            auto staged = packages_.StageBulk(desc_.target.data, Move(bytes));
            if (!staged) {
                return Result<void>::Failure(staged.Error());
            }

            depthSamples_[index] = staged.Value();
        }

        return Result<void>::Success();
    }

    Result<void> StageVolumes() noexcept {
        for (usize number = 0; number < desc_.volumeMismatches.Size(); ++number) {
            const BakedVolumeParts& volume = *desc_.publish.volume;
            const BakedVolumePart& part = volume.parts[number];
            if (part.level != desc_.level) {
                continue;
            }

            if (desc_.volumeMismatches[number] == BakeVolumeMismatch::Grid) {
                isVolumeDropped_ = true;
                continue;
            }

            // 도중에 실패해도 넣은 층을 되돌릴 수 있게 먼저 기록한다.
            auto added = volumes_.TryEmplaceBack();
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            StagedVolumePart& staged = *added.Value();
            staged.part = &part;
            auto done = part.isMain ? StageLayer(volume.mainIndirection, staged.indirection)
                                    : Result<void>::Success();
            done = done ? StageLayer(part.ambientVector, staged.ambientVector) : Move(done);
            for (uint32 layer = 0; layer < VolumeLightmapShLayerCount && done; ++layer) {
                done = StageLayer(part.shCoefficients[layer], staged.shCoefficients[layer]);
            }

            done = done ? StageLayer(part.skyBentNormal, staged.skyBentNormal) : Move(done);
            done =
                done ? StageLayer(part.directionalLightShadowing, staged.directionalLightShadowing)
                     : Move(done);
            if (!done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    Result<void> StageLayer(const Array<uint8>& layer, BulkDataRef& out) noexcept {
        if (layer.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<uint8> bytes(detail::IgnisAllocator());
        if (auto copied = bytes.TryAppend(layer.View()); !copied) {
            return copied;
        }

        auto staged = packages_.StageBulk(desc_.target.data, Move(bytes));
        if (!staged) {
            return Result<void>::Failure(staged.Error());
        }

        out = staged.Value();
        return Result<void>::Success();
    }

    static Result<void> FillAndSwap(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle asset, void* user) noexcept {
        DataEdit& self = *static_cast<DataEdit*>(user);
        if (auto made = self.MakeValues(registry, access, asset); !made) {
            return made;
        }

        const LevelLightingInput input{self.desc_.publish,        self.desc_.level,
                                       self.desc_.publishId,      self.textures_.View(),
                                       self.depthSamples_.View(), self.volumes_.View(),
                                       self.isVolumeDropped_};
        if (auto filled = FillLevelLightingValues(input, self.values_.Value()); !filled) {
            return filled;
        }

        if (auto swapped = self.values_.Value().Swap(registry, access, asset); !swapped) {
            return swapped;
        }

        self.isSwapped_ = true;
        auto resolved = registry.Resolve<LevelLightingData>(access, asset);
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        auto value = resolved.Value().Get();
        return value ? value.Value()->Validate() : Result<void>::Failure(value.Error());
    }

    // 객체의 배열과 맞바꿀 값이므로 객체의 allocator로 만든다.
    Result<void> MakeValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle asset) noexcept {
        auto resolved = registry.Resolve<LevelLightingData>(access, asset);
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        auto value = resolved.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        values_.Emplace(value.Value()->instances.GetAllocator());
        return Result<void>::Success();
    }

    static Result<void> SwapBack(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle asset, void* user) noexcept {
        return static_cast<LevelLightingValues*>(user)->Swap(registry, access, asset);
    }

    void Restore() noexcept {
        const AssetId id = desc_.target.data;
        bool isRestored = !values_.HasValue() || !values_.Value().isBroken;
        if (isSwapped_) {
            isRestored =
                packages_.WriteSaveFields(id, &DataEdit::SwapBack, &values_.Value()).IsOk();
        }

        for (const BulkDataRef& samples : depthSamples_) {
            if (!samples.IsEmpty()) {
                (void)packages_.UnstageBulk(id, samples);
            }
        }

        for (const StagedVolumePart& volume : volumes_) {
            volume.ForEachLayer([&](const BulkDataRef& layer) noexcept {
                if (!layer.IsEmpty()) {
                    (void)packages_.UnstageBulk(id, layer);
                }
            });
        }

        // 새 패키지는 부르는 쪽이 닫는다.
        if (desc_.target.isNewData) {
            return;
        }

        isRestored = isRestored && packages_.SetImportState(id, Move(oldState_)).IsOk() &&
                     packages_.SetDirty(id, wasDirty_).IsOk();
        if (!isRestored) {
            // 새 텍스처를 가리키는 채로 두면 그 텍스처를 지울 수 없고, 깊이 맵과 볼륨의 bulk는 방금
            // 뺐다. 파일에는 이전 내용이 있다.
            if (!packages_.Close(id)) {
                (void)packages_.WriteSaveFields(id, &DataEdit::ClearLighting, nullptr);
                Log::Warning(LogIgnisPublish,
                             "Open lighting data {Path} could not be restored after a failed "
                             "publish and lost its lighting in memory; the file is unchanged",
                             desc_.target.dataPath.View());
            }
        }
    }

    static Result<void> ClearLighting(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle asset, void*) noexcept {
        auto borrowed = registry.ResolveForWrite<LevelLightingData>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        // 비운 자료가 최신으로 보이면 다시 굽지 않는다.
        value.Value()->bakeFingerprint = 0;
        value.Value()->instances.Clear();
        value.Value()->lights.Clear();
        value.Value()->volumes.Clear();
        return registry.ClearElements(access, asset, value.Value()->atlases);
    }

    const CommitLightingDesc& desc_;
    EditorPackageSet& packages_;
    EditorImportState oldState_;
    bool wasDirty_ = false;
    Array<LightmapTextureHandles> textures_;
    Array<BulkDataRef> depthSamples_;
    Array<StagedVolumePart> volumes_;
    bool isVolumeDropped_ = false;
    Optional<LevelLightingValues> values_;
    // 객체가 새 값을 갖고 있고 values_가 이전 값이다.
    bool isSwapped_ = false;
};

} // namespace

} // namespace CommitLightingData_cpp

Result<void> CommitLightingData(const CommitLightingDesc& desc) noexcept {
    CommitLightingData_cpp::DataEdit edit(desc);
    return edit.Run();
}

} // namespace rocks::bake_publish
