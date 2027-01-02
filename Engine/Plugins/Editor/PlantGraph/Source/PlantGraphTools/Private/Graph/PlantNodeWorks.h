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

// MakePlantSettings가 만든 값이 온전한지 본다. 기본 곡선이나 항목이 빠진 채로 계산하면 틀린 결과를
// 기억하게 된다. 오류: 할당 실패.
template <class Settings>
Result<void> CheckNewPlantSettings(const Settings& settings) noexcept {
    if constexpr (requires { settings.HasDefaultCurves(); }) {
        return settings.HasDefaultCurves() ? Result<void>::Success()
                                           : Result<void>::Failure(ErrorCode::OutOfMemory);
    } else if constexpr (requires { settings.HasDefaults(); }) {
        return settings.HasDefaults() ? Result<void>::Success()
                                      : Result<void>::Failure(ErrorCode::OutOfMemory);
    } else {
        return Result<void>::Success();
    }
}

// record를 settings에 읽는다. settings는 MakePlantSettings가 만든 값이다. Record는 Registry의
// allocator로 읽어야 하므로, settings의 allocator로 옮겨 담아 Registry의 메모리를 남기지 않는다.
template <class Settings>
Result<void> LoadPlantSettings(const PlantSettingsSource& source, Settings& settings) noexcept {
    if (source.record.IsEmpty()) {
        return CheckNewPlantSettings(settings);
    }

    auto lease =
        source.objects.Types().AcquireValueType(GeneratedType<Settings>::Id(), TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    Settings loaded = MakePlantSettings<Settings>(source.objects.ObjectAllocator());
    if (auto made = CheckNewPlantSettings(loaded); !made) {
        return made;
    }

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

// 키우거나 메시를 만드는 계산의 오류를 뼈대가 어긴 규칙으로 바꾼다. 설정과 뼈대는 이미 검사했으므로
// InvalidArgument는 값이 유한하지 않게 된 것이다.
inline PlantSkeletonFault FaultOfPlantWork(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::CapacityExceeded:
        return PlantSkeletonFault::TooLarge;
    case ErrorCode::InvalidArgument:
        return PlantSkeletonFault::BadValue;
    default:
        return PlantSkeletonFault::None;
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

// Work를 만들어 설정을 읽힌다. Work는 allocator로 만들고 `Result<void> Load(source)`가 있다.
template <class Work>
Result<UniquePtr<PlantNodeWork>> MakeLoadedPlantWork(const PlantSettingsSource& source) noexcept {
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

template <class Settings, auto Compute>
Result<UniquePtr<PlantNodeWork>> MakePlantWork(const PlantSettingsSource& source) noexcept {
    return MakeLoadedPlantWork<PlantComputeWork<Settings, Compute>>(source);
}

} // namespace rocks::plant
