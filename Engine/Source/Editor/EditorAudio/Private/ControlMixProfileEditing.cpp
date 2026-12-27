#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlMixProfileEditing.h"

#include "EditorAssetRead.h"
#include "EditorAudioLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <AudioAssets/Modulation/ControlModulationLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EngineAudio/ControlMixProfile.h>
#include <EngineAudio/ControlMixProfileStage.h>
#include <EngineAudio/ControlMixProfiles.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>

// 컨트롤 믹스 편집기의 프로필 저장과 불러오기다(Docs/Design/AudioSystem 3.65.3절).
namespace rocks::editor {

namespace {

constexpr StringView StagesField = "stages";
constexpr StringView LoadTitle = "Load Control Mix Profile";

// 프로필 단계와 그 버스 객체다.
struct BusStage {
    ControlMixProfileStage value{};
    ObjectHandle bus{};
};

Result<const ControlMix*> MixOf(const ControlMixEditTarget& target) noexcept {
    auto mix =
        ReadAs<ControlMix>(target.packages->Registry(), target.packages->Access(), target.mix);
    return mix && mix.Value() == nullptr
               ? Result<const ControlMix*>::Failure(ErrorCode::TypeMismatch)
               : Move(mix);
}

// 손으로 고친 파일의 값을 에셋에 넣기 전에 본다.
Result<void> CheckStages(Span<const ControlMixProfileStage> stages) noexcept {
    if (stages.Size() > MaxControlMixStages) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize index = 0; index < stages.Size(); ++index) {
        const ControlMixProfileStage& stage = stages[index];
        bool valid = math::IsFinite(stage.value) && math::IsFinite(stage.attackSeconds) &&
                     math::IsFinite(stage.releaseSeconds) && stage.attackSeconds >= 0.0f &&
                     stage.releaseSeconds >= 0.0f;
        for (usize before = 0; before < index; ++before) {
            valid = valid && stages[before].bus != stage.bus;
        }

        if (!valid) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// 버스 에셋을 열어 그 객체를 얻는다. 없는 에셋이거나 버스가 아니면 null이다.
Result<ObjectHandle> OpenBus(EditorPackageSet& packages, AssetId bus) noexcept {
    using Opened = Result<ObjectHandle>;
    const AssetIndex* index = packages.Index();
    if (packages.Find(bus) == nullptr) {
        if (index == nullptr || !index->FindById(bus)) {
            return Opened::Success({});
        }

        if (auto opened = packages.Open(bus); !opened) {
            return Opened::Failure(opened.Error());
        }
    }

    const EditorPackageInfo* info = packages.Find(bus);
    if (info == nullptr) {
        return Opened::Success({});
    }

    auto object = packages.Registry().FindChild(packages.Access(), info->package, "");
    if (!object) {
        return object;
    }

    auto read = ReadAs<ControlBus>(packages.Registry(), packages.Access(), object.Value());
    if (!read) {
        return Opened::Failure(read.Error());
    }

    return Opened::Success(read.Value() != nullptr ? object.Value() : ObjectHandle{});
}

Result<bool> WriteStages(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle handle, Span<const BusStage> stages) noexcept {
    using Written = Result<bool>;
    auto borrowed = registry.ResolveForWrite<ControlMix>(access, handle);
    if (!borrowed) {
        return Written::Failure(borrowed.Error());
    }

    auto mix = borrowed.Value().Get();
    if (!mix) {
        return Written::Failure(mix.Error());
    }

    StructRefArray<ControlMixStage>& target = mix.Value()->stages;
    if (auto cleared = registry.ClearElements(access, handle, target); !cleared) {
        return Written::Failure(cleared.Error());
    }

    for (const BusStage& stage : stages) {
        auto index = registry.AddElement(access, handle, target);
        if (!index) {
            return Written::Failure(index.Error());
        }

        ControlMixStage& added = target[index.Value()];
        added.value = stage.value.value;
        added.attackTime = stage.value.attackSeconds;
        added.releaseTime = stage.value.releaseSeconds;
        if (auto set = registry.SetElementReference(access, handle, target, index.Value(),
                                                    added.bus, stage.bus);
            !set) {
            return Written::Failure(set.Error());
        }
    }

    return Written::Success(true);
}

} // namespace

Result<void> SaveMixToProfile(config::ConfigContext& settings, const ControlMixEditTarget& target,
                              uint32 index, Allocator& allocator) noexcept {
    auto mix = MixOf(target);
    if (!mix) {
        return Result<void>::Failure(mix.Error());
    }

    auto made =
        mix.Value()->MakeRef(allocator, target.packages->Registry(), target.packages->Access());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ControlMixData& data = *made.Value();
    Array<ControlMixProfileStage> stages(allocator);
    for (uint32 at = 0; at < data.stageCount; ++at) {
        const ControlMixStageValue& stage = data.stages[at];
        if (auto pushed = stages.TryPushBack({.bus = stage.bus->asset,
                                              .value = stage.value,
                                              .attackSeconds = stage.attackSeconds,
                                              .releaseSeconds = stage.releaseSeconds});
            !pushed) {
            return pushed;
        }
    }

    return StoreControlMixProfile(settings, platform::PhysicalFileSystem(), data.asset, index,
                                  stages.View());
}

Result<uint32> LoadMixFromProfile(const config::ConfigContext& settings,
                                  const ControlMixEditTarget& target, uint32 index,
                                  Allocator& allocator) noexcept {
    using Loaded = Result<uint32>;
    auto mix = MixOf(target);
    if (!mix) {
        return Loaded::Failure(mix.Error());
    }

    const AssetId id = mix.Value()->Id();
    const ControlMixProfile* profile = FindControlMixProfile(settings, id, index);
    if (profile == nullptr) {
        return Loaded::Failure(ErrorCode::NotFound);
    }

    if (auto valid = CheckStages(profile->stages.View()); !valid) {
        return Loaded::Failure(valid.Error());
    }

    EditorPackageSet& packages = *target.packages;
    ObjectRegistry& registry = packages.Registry();
    Array<BusStage> stages(allocator);
    uint32 skipped = 0;
    for (const ControlMixProfileStage& stage : profile->stages) {
        auto bus = OpenBus(packages, stage.bus);
        if (!bus) {
            return Loaded::Failure(bus.Error());
        }

        if (bus.Value().IsNull()) {
            Log::Warning(LogEditorAudio,
                         "Profile {Index} of {Mix} names control bus {Bus}, which does not exist; "
                         "the stage is skipped",
                         index, id, stage.bus);
            ++skipped;
            continue;
        }

        if (auto pushed = stages.TryPushBack({.value = stage, .bus = bus.Value()}); !pushed) {
            return Loaded::Failure(pushed.Error());
        }
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(registry, packages.Access(), target.mix, StagesField, path);
        !parsed) {
        return Loaded::Failure(parsed.Error());
    }

    const Guid fields[] = {path.View().steps[0].fieldId};
    CommandHeader header;
    header.document = target.document->Id();
    const CommandResult result = target.commands->EditFields(
        header, Span<const ObjectHandle>(&target.mix, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&registry, &packages, &stages](ObjectHandle object, uint32) noexcept {
                return WriteStages(registry, packages.Access(), object, stages.View());
            }),
        LoadTitle);
    if (result.IsSuccess()) {
        return Loaded::Success(skipped);
    }

    Log::Warning(LogEditorAudio, "Profile {Index} could not be put into {Mix}: {Status} ({Issue})",
                 index, id, CommandStatusName(result.status), CommandIssueName(result.issue));
    // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
    return Loaded::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                           : result.error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
