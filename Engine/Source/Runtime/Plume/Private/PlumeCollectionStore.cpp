#include <Plume/PlumeCollectionStore.h>

#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Float16.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/PlumeStoredParameterCheck.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

constexpr usize StorePositionComponents = 3;
// bool 표현이다(PlumeParameterStore::SetBool과 같다 — 참은 모든 bit).
constexpr int32 StoreBoolTrue = -1;
constexpr int32 StoreBoolFalse = 0;

// override 하나를 입힐 자리다(검사를 모두 마친 뒤 쓴다).
struct StoreOverride {
    int32 entry = -1;
    const PlumeStoredParameter* stored = nullptr;
    int32 object = -1; // overrides의 객체 차례(객체·포트만)
};

} // namespace

Result<SharedPtr<PlumeCollectionStore>>
PlumeCollectionStore::Create(Allocator& allocator,
                             SharedPtr<const PlumeCollectionLayout> layout) noexcept {
    using Out = Result<SharedPtr<PlumeCollectionStore>>;
    if (!layout) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<PlumeCollectionStore>::TryMake(allocator, allocator, layout);
    if (!made) {
        return made;
    }

    PlumeCollectionStore& store = *made.Value();
    const Span<const uint8> defaults = layout->Defaults();
    const Span<const ObjectHandle> objects = layout->DefaultObjects();
    if (auto sized = store.written_.TryResize(defaults.Size()); !sized) {
        return Out::Failure(sized.Error());
    }

    if (auto sized = store.published_.TryResize(defaults.Size()); !sized) {
        return Out::Failure(sized.Error());
    }

    if (!defaults.IsEmpty()) {
        platform::MemoryCopy(store.written_.Data(), defaults.Data(), defaults.Size());
        platform::MemoryCopy(store.published_.Data(), defaults.Data(), defaults.Size());
    }

    for (const ObjectHandle object : objects) {
        if (auto pushed = store.objects_.TryPushBack(object); !pushed) {
            return Out::Failure(pushed.Error());
        }

        if (auto pushed = store.ports_.TryEmplaceBack(); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    return made;
}

PlumeCollectionStore::PlumeCollectionStore(Allocator& allocator,
                                           SharedPtr<const PlumeCollectionLayout> layout) noexcept
    : allocator_(&allocator), layout_(Move(layout)), written_(allocator), published_(allocator),
      objects_(allocator), ports_(allocator), warned_(allocator), warnedDriven_(allocator) {
}

PlumeCollectionStore::~PlumeCollectionStore() noexcept = default;

Result<void> PlumeCollectionStore::ApplyOverrides(Span<const PlumeStoredParameter> overrides,
                                                  Span<const ObjectHandle> objects,
                                                  NamePool& names) noexcept {
    // 1) 모두 검사하고 자리를 정한다(객체 수가 틀리면 아무것도 바꾸지 않는다).
    Array<StoreOverride> plan(*allocator_);
    int32 objectCount = 0;
    const Span<const PlumeCollectionLayoutEntry> entries = layout_->Entries();
    for (const PlumeStoredParameter& stored : overrides) {
        auto nameText = names.Acquire(stored.name);
        if (!nameText) {
            return Result<void>::Failure(nameText.Error());
        }

        const StringView name = nameText.Value().View();
        auto type = PlumeCheckStoredParameter(stored, names);
        if (!type) {
            if (type.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(type.Error());
            }

            Log::Warning(LogPlume,
                         "Plume parameter collection {Namespace}: override {Name} is not a valid "
                         "stored value and is skipped",
                         layout_->Namespace(), name);
            continue;
        }

        const bool holdsObject = PlumeStoredHoldsObject(type.Value());
        const int32 object = holdsObject ? objectCount++ : -1;
        const int32 entry = layout_->Find(name);
        if (entry < 0) {
            Log::Warning(LogPlume,
                         "Plume parameter collection {Namespace} does not declare override {Name}; "
                         "it is skipped",
                         layout_->Namespace(), name);
            continue;
        }

        if (entries[static_cast<usize>(entry)].type != type.Value()) {
            Log::Warning(
                LogPlume,
                "Plume parameter collection {Namespace} declares {Name} as {Declared}, but "
                "the override is {Override}; it is skipped",
                layout_->Namespace(), name,
                PlumeTypeRegistry::Name(entries[static_cast<usize>(entry)].type),
                PlumeTypeRegistry::Name(type.Value()));
            continue;
        }

        if (auto pushed = plan.TryPushBack(StoreOverride{entry, &stored, object}); !pushed) {
            return pushed;
        }
    }

    if (static_cast<usize>(objectCount) != objects.Size()) {
        Log::Error(LogPlume,
                   "Plume parameter collection {Namespace}: an override has {Objects} objects for "
                   "{Expected} object or data port overrides",
                   layout_->Namespace(), objects.Size(), objectCount);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 2) 쓴다.
    for (const StoreOverride& item : plan) {
        const PlumeCollectionLayoutEntry& entry = entries[static_cast<usize>(item.entry)];
        if (entry.objectSlot >= 0) {
            objects_[static_cast<usize>(entry.objectSlot)] =
                objects[static_cast<usize>(item.object)];
        } else if (entry.size > 0) {
            platform::MemoryCopy(written_.Data() + entry.offset, item.stored->value.Data(),
                                 entry.size);
        }
    }

    dirty_ = true;
    return Result<void>::Success();
}

Result<void>
PlumeCollectionStore::ResetToLayout(SharedPtr<const PlumeCollectionLayout> layout) noexcept {
    if (!layout || !layout_->SameShape(*layout)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const uint8> defaults = layout->Defaults();
    if (!defaults.IsEmpty()) {
        platform::MemoryCopy(written_.Data(), defaults.Data(), defaults.Size());
    }

    const Span<const ObjectHandle> objects = layout->DefaultObjects();
    for (usize slot = 0; slot < objects.Size(); ++slot) {
        objects_[slot] = objects[slot];
    }

    layout_ = Move(layout);
    dirty_ = true;
    return Result<void>::Success();
}

Result<void> PlumeCollectionStore::SetPortRuntime(int32 slot,
                                                  UniquePtr<PlumePortRuntime> runtime) noexcept {
    if (!runtime || slot < 0 || static_cast<usize>(slot) >= ports_.Size() ||
        ports_[static_cast<usize>(slot)]) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlumeCollectionLayoutEntry& entry : layout_->Entries()) {
        if (entry.objectSlot == slot) {
            if (PlumeTypeRegistry::Layout(entry.type)->typeClass != PlumeTypeClass::DataPort) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            ports_[static_cast<usize>(slot)] = Move(runtime);
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlumeCollectionStore::SetFloat(StringView name, float value) noexcept {
    return Write(name, PlumeTypes::Float, &value, sizeof(value));
}

Result<void> PlumeCollectionStore::SetHalf(StringView name, float value) noexcept {
    const uint16 bits = Float16::FromFloat(value).bits;
    return Write(name, PlumeTypes::Half, &bits, sizeof(bits));
}

Result<void> PlumeCollectionStore::SetInt(StringView name, int32 value) noexcept {
    return Write(name, PlumeTypes::Int, &value, sizeof(value));
}

Result<void> PlumeCollectionStore::SetBool(StringView name, bool value) noexcept {
    const int32 bits = value ? StoreBoolTrue : StoreBoolFalse;
    return Write(name, PlumeTypes::Bool, &bits, sizeof(bits));
}

Result<void> PlumeCollectionStore::SetVec2(StringView name, const Vec2& value) noexcept {
    const float components[] = {value.x, value.y};
    return Write(name, PlumeTypes::Vec2, components, sizeof(components));
}

Result<void> PlumeCollectionStore::SetVec3(StringView name, const Vec3& value) noexcept {
    const float components[] = {value.x, value.y, value.z};
    return Write(name, PlumeTypes::Vec3, components, sizeof(components));
}

Result<void> PlumeCollectionStore::SetVec4(StringView name, const Vec4& value) noexcept {
    const float components[] = {value.x, value.y, value.z, value.w};
    return Write(name, PlumeTypes::Vec4, components, sizeof(components));
}

Result<void> PlumeCollectionStore::SetColor(StringView name, const LinearColor& value) noexcept {
    const float components[] = {value.r, value.g, value.b, value.a};
    return Write(name, PlumeTypes::Color, components, sizeof(components));
}

Result<void> PlumeCollectionStore::SetQuat(StringView name, const Quat& value) noexcept {
    const float components[] = {value.x, value.y, value.z, value.w};
    return Write(name, PlumeTypes::Quat, components, sizeof(components));
}

Result<void> PlumeCollectionStore::SetMatrix(StringView name, const Mat4& value) noexcept {
    return Write(name, PlumeTypes::Matrix, value.m, sizeof(value.m));
}

Result<void> PlumeCollectionStore::SetPosition(StringView name, const Vec3d& value) noexcept {
    const double components[StorePositionComponents] = {value.x, value.y, value.z};
    return Write(name, PlumeTypes::Position, components, sizeof(components));
}

Result<void> PlumeCollectionStore::SetDouble(StringView name, double value) noexcept {
    return Write(name, PlumeTypes::Double, &value, sizeof(value));
}

Result<void> PlumeCollectionStore::SetValue(StringView name, PlumeTypeId type,
                                            Span<const uint8> bytes) noexcept {
    return Write(name, type, bytes.Data(), bytes.Size());
}

Result<float> PlumeCollectionStore::GetFloat(StringView name) const noexcept {
    float value = 0.0f;
    if (auto read = Read(name, PlumeTypes::Float, &value, sizeof(value)); !read) {
        return Result<float>::Failure(read.Error());
    }

    return Result<float>::Success(value);
}

Result<float> PlumeCollectionStore::GetHalf(StringView name) const noexcept {
    uint16 bits = 0;
    if (auto read = Read(name, PlumeTypes::Half, &bits, sizeof(bits)); !read) {
        return Result<float>::Failure(read.Error());
    }

    return Result<float>::Success(Float16::FromBits(bits).ToFloat());
}

Result<int32> PlumeCollectionStore::GetInt(StringView name) const noexcept {
    int32 value = 0;
    if (auto read = Read(name, PlumeTypes::Int, &value, sizeof(value)); !read) {
        return Result<int32>::Failure(read.Error());
    }

    return Result<int32>::Success(value);
}

Result<bool> PlumeCollectionStore::GetBool(StringView name) const noexcept {
    int32 value = 0;
    if (auto read = Read(name, PlumeTypes::Bool, &value, sizeof(value)); !read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(value != 0);
}

Result<Vec2> PlumeCollectionStore::GetVec2(StringView name) const noexcept {
    float components[2] = {};
    if (auto read = Read(name, PlumeTypes::Vec2, components, sizeof(components)); !read) {
        return Result<Vec2>::Failure(read.Error());
    }

    return Result<Vec2>::Success(Vec2(components[0], components[1]));
}

Result<Vec3> PlumeCollectionStore::GetVec3(StringView name) const noexcept {
    float components[3] = {};
    if (auto read = Read(name, PlumeTypes::Vec3, components, sizeof(components)); !read) {
        return Result<Vec3>::Failure(read.Error());
    }

    return Result<Vec3>::Success(Vec3(components[0], components[1], components[2]));
}

Result<Vec4> PlumeCollectionStore::GetVec4(StringView name) const noexcept {
    float components[4] = {};
    if (auto read = Read(name, PlumeTypes::Vec4, components, sizeof(components)); !read) {
        return Result<Vec4>::Failure(read.Error());
    }

    return Result<Vec4>::Success(Vec4(components[0], components[1], components[2], components[3]));
}

Result<LinearColor> PlumeCollectionStore::GetColor(StringView name) const noexcept {
    float components[4] = {};
    if (auto read = Read(name, PlumeTypes::Color, components, sizeof(components)); !read) {
        return Result<LinearColor>::Failure(read.Error());
    }

    return Result<LinearColor>::Success(
        LinearColor(components[0], components[1], components[2], components[3]));
}

Result<Quat> PlumeCollectionStore::GetQuat(StringView name) const noexcept {
    float components[4] = {};
    if (auto read = Read(name, PlumeTypes::Quat, components, sizeof(components)); !read) {
        return Result<Quat>::Failure(read.Error());
    }

    return Result<Quat>::Success(Quat(components[0], components[1], components[2], components[3]));
}

Result<Mat4> PlumeCollectionStore::GetMatrix(StringView name) const noexcept {
    Mat4 value;
    if (auto read = Read(name, PlumeTypes::Matrix, value.m, sizeof(value.m)); !read) {
        return Result<Mat4>::Failure(read.Error());
    }

    return Result<Mat4>::Success(value);
}

Result<Vec3d> PlumeCollectionStore::GetPosition(StringView name) const noexcept {
    double components[StorePositionComponents] = {};
    if (auto read = Read(name, PlumeTypes::Position, components, sizeof(components)); !read) {
        return Result<Vec3d>::Failure(read.Error());
    }

    return Result<Vec3d>::Success(Vec3d(components[0], components[1], components[2]));
}

Result<double> PlumeCollectionStore::GetDouble(StringView name) const noexcept {
    double value = 0.0;
    if (auto read = Read(name, PlumeTypes::Double, &value, sizeof(value)); !read) {
        return Result<double>::Failure(read.Error());
    }

    return Result<double>::Success(value);
}

Result<void> PlumeCollectionStore::GetValue(StringView name, PlumeTypeId type,
                                            Span<uint8> out) const noexcept {
    return Read(name, type, out.Data(), out.Size());
}

bool PlumeCollectionStore::Publish() noexcept {
    if (!dirty_) {
        return false;
    }

    if (!written_.IsEmpty()) {
        platform::MemoryCopy(published_.Data(), written_.Data(), written_.Size());
    }

    ++revision_;
    dirty_ = false;
    return true;
}

bool PlumeCollectionStore::IsDirty() const noexcept {
    return dirty_;
}

Span<const uint8> PlumeCollectionStore::Published() const noexcept {
    return published_.View();
}

Span<const uint8> PlumeCollectionStore::Written() const noexcept {
    return written_.View();
}

const PlumeCollectionLayout& PlumeCollectionStore::Layout() const noexcept {
    return *layout_;
}

const SharedPtr<const PlumeCollectionLayout>& PlumeCollectionStore::LayoutRef() const noexcept {
    return layout_;
}

ObjectHandle PlumeCollectionStore::ObjectAt(int32 slot) const noexcept {
    return objects_[static_cast<usize>(slot)];
}

PlumePortRuntime* PlumeCollectionStore::PortRuntimeAt(int32 slot) const noexcept {
    return ports_[static_cast<usize>(slot)].Get();
}

uint64 PlumeCollectionStore::Revision() const noexcept {
    return revision_;
}

Result<int32> PlumeCollectionStore::Lookup(StringView name, PlumeTypeId type,
                                           bool write) const noexcept {
    const int32 index = layout_->Find(name);
    if (index < 0) {
        WarnOnce(name, write ? "Set: not declared" : "Get: not declared", PlumeTypeId{},
                 PlumeTypeId{});
        return Result<int32>::Failure(ErrorCode::NotFound);
    }

    const PlumeCollectionLayoutEntry& entry = layout_->Entries()[static_cast<usize>(index)];
    if (entry.type != type || entry.objectSlot >= 0) {
        WarnOnce(name, write ? "Set: type mismatch" : "Get: type mismatch", entry.type, type);
        return Result<int32>::Failure(ErrorCode::TypeMismatch);
    }

    // 머티리얼 컬렉션이 정하는 값이다(UE CheckConflictWithSourceMpc — 이름 비교는 고침, PUD520).
    if (write && layout_->IsDriven(static_cast<usize>(index))) {
        WarnDrivenOnce(name);
        return Result<int32>::Failure(ErrorCode::Unsupported);
    }

    return Result<int32>::Success(index);
}

Result<void> PlumeCollectionStore::Write(StringView name, PlumeTypeId type, const void* bytes,
                                         usize size) noexcept {
    auto index = Lookup(name, type, true);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const PlumeCollectionLayoutEntry& entry = layout_->Entries()[static_cast<usize>(index.Value())];
    if (entry.size != size) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::MemoryCopy(written_.Data() + entry.offset, bytes, size);
    dirty_ = true;
    return Result<void>::Success();
}

Result<void> PlumeCollectionStore::Read(StringView name, PlumeTypeId type, void* bytes,
                                        usize size) const noexcept {
    auto index = Lookup(name, type, false);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    const PlumeCollectionLayoutEntry& entry = layout_->Entries()[static_cast<usize>(index.Value())];
    if (entry.size != size) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::MemoryCopy(bytes, written_.Data() + entry.offset, size);
    return Result<void>::Success();
}

bool PlumeCollectionStore::FirstWarning(Array<String>& warned, StringView name) const noexcept {
    for (const String& earlier : warned) {
        if (EqualsIgnoringAsciiCase(earlier.View(), name)) {
            return false;
        }
    }

    // 기억하지 못하면(메모리 부족) 다음에 또 낸다 — 경고가 빠지는 것보다 낫다.
    if (auto added = warned.TryEmplaceBack(*allocator_); added) {
        (void)added.Value()->TryAppend(name);
    }

    return true;
}

void PlumeCollectionStore::WarnDrivenOnce(StringView name) const noexcept {
    if (!FirstWarning(warnedDriven_, name)) {
        return;
    }

    Log::Warning(LogPlume,
                 "Plume collection {Collection} parameter {Name} is driven by material collection "
                 "{Material}; set it on the material collection instead",
                 layout_->Asset(), name, layout_->MaterialCollection());
}

Result<void> PlumeCollectionStore::Relink(SharedPtr<const PlumeCollectionLayout> layout) noexcept {
    if (!layout || !layout->SameShape(*layout_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout_ = Move(layout);
    return Result<void>::Success();
}

Result<bool> PlumeCollectionStore::WriteDriven(usize entry, Span<const uint8> bytes) noexcept {
    const Span<const PlumeCollectionLayoutEntry> entries = layout_->Entries();
    if (entry >= entries.Size() || entries[entry].size != bytes.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    uint8* const at = written_.Data() + entries[entry].offset;
    if (platform::MemoryCompare(at, bytes.Data(), bytes.Size()) == 0) {
        return Result<bool>::Success(false);
    }

    platform::MemoryCopy(at, bytes.Data(), bytes.Size());
    dirty_ = true;
    return Result<bool>::Success(true);
}

void PlumeCollectionStore::WarnOnce(StringView name, StringView message, PlumeTypeId actual,
                                    PlumeTypeId requested) const noexcept {
    if (!FirstWarning(warned_, name)) {
        return;
    }

    if (actual.IsValid()) {
        Log::Warning(LogPlume,
                     "Plume parameter collection {Namespace}: {Message} for {Name} ({Declared}, "
                     "requested {Requested})",
                     layout_->Namespace(), message, name, PlumeTypeRegistry::Name(actual),
                     PlumeTypeRegistry::Name(requested));
        return;
    }

    Log::Warning(LogPlume, "Plume parameter collection {Namespace}: {Message} for {Name}",
                 layout_->Namespace(), message, name);
}

} // namespace rocks
