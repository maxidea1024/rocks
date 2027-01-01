#pragma once

#include <Base/TypeTraits.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>

// 설정 struct 하나와 계산 함수 하나로 노드의 계산을 만든다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

// 배열을 지녀 allocator로 만들고 TryCopyFrom으로 복사하는 설정이다.
template <class Settings>
concept PlantSettingsWithMemory =
    requires(Settings& to, const Settings& from) { to.TryCopyFrom(from); };

template <class Settings>
Settings MakePlantSettings(Allocator& allocator) noexcept {
    if constexpr (PlantSettingsWithMemory<Settings>) {
        return Settings(allocator);
    } else {
        return Settings();
    }
}

// record를 settings에 읽는다. Record는 Registry의 allocator로 읽어야 하므로, settings의 allocator로
// 옮겨 담아 Registry의 메모리를 남기지 않는다.
template <class Settings>
Result<void> LoadPlantSettings(const PlantSettingsSource& source, Settings& settings) noexcept {
    if (source.record.IsEmpty()) {
        return Result<void>::Success();
    }

    auto lease =
        source.objects.Types().AcquireValueType(GeneratedType<Settings>::Id(), TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    Settings loaded = MakePlantSettings<Settings>(source.objects.ObjectAllocator());
    if (auto read = LoadStructRecord(source.allocator, source.objects, source.access, source.record,
                                     lease.Value(), &loaded);
        !read) {
        return read;
    }

    if (auto valid = Settings::Validate(loaded); !valid) {
        return valid;
    }

    if constexpr (PlantSettingsWithMemory<Settings>) {
        return settings.TryCopyFrom(loaded);
    } else {
        settings = loaded;
        return Result<void>::Success();
    }
}

template <class Settings>
const TypeSchema& PlantSettingsSchema() noexcept {
    return GeneratedType<Settings>::Schema();
}

// Compute는 `Result<PlantValue>(const Settings&, PlantNodeCall&) noexcept`다.
template <class Settings, auto Compute>
class PlantComputeWork final : public PlantNodeWork {
public:
    explicit PlantComputeWork(Allocator& allocator) noexcept
        : settings_(MakePlantSettings<Settings>(allocator)) {
    }

    Result<void> Load(const PlantSettingsSource& source) noexcept {
        return LoadPlantSettings(source, settings_);
    }

    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override {
        return Compute(settings_, call);
    }

private:
    Settings settings_;
};

template <class Settings, auto Compute>
Result<UniquePtr<PlantNodeWork>> MakePlantWork(const PlantSettingsSource& source) noexcept {
    using Work = PlantComputeWork<Settings, Compute>;
    using Made = Result<UniquePtr<PlantNodeWork>>;
    auto work = UniquePtr<Work>::TryMake(source.allocator, source.allocator);
    if (!work) {
        return Made::Failure(work.Error());
    }

    if (auto loaded = work.Value()->Load(source); !loaded) {
        return Made::Failure(loaded.Error());
    }

    return Made::Success(UniquePtr<PlantNodeWork>(Move(work.Value())));
}

} // namespace rocks::plant
