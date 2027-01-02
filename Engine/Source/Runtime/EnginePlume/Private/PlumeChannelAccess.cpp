#include <EnginePlume/PlumeChannelAccess.h>

#include "EnginePlumeAllocator.h"
#include "EnginePlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeChannelAccessContext.generated.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <Platform/Memory.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 값 종류 하나의 게임 저장 byte 수다(12.14.5절 표 — float·vec·quat·position은 double, color는
// float 4, int·bool은 int32, id는 int32 2).
usize KindBytes(PlumeChannelValueKind kind) noexcept {
    switch (kind) {
    case PlumeChannelValueKind::Float:
        return sizeof(double);
    case PlumeChannelValueKind::Vec2:
        return 2 * sizeof(double);
    case PlumeChannelValueKind::Vec3:
    case PlumeChannelValueKind::Position:
        return 3 * sizeof(double);
    case PlumeChannelValueKind::Vec4:
    case PlumeChannelValueKind::Quat:
        return 4 * sizeof(double);
    case PlumeChannelValueKind::Color:
        return 4 * sizeof(float);
    case PlumeChannelValueKind::Int:
    case PlumeChannelValueKind::Bool:
        return sizeof(int32);
    case PlumeChannelValueKind::Id:
        return 2 * sizeof(int32);
    }

    return 0;
}

bool Warned(const Array<String>& warned, StringView name) noexcept {
    for (const String& item : warned) {
        if (EqualsIgnoringAsciiCase(item.View(), name)) {
            return true;
        }
    }

    return false;
}

// 이름 판의 찾기 실패를 이름마다 한 번 알린다(PUD580 — UE는 조용히 버린다).
void WarnName(Allocator* allocator, Array<String>& warned, StringView name, ErrorCode error,
              PlumeChannelValueKind kind, const char* what) noexcept {
    if (allocator == nullptr || Warned(warned, name)) {
        return;
    }

    String copy(*allocator);
    if (copy.TryAppend(name)) {
        (void)warned.TryPushBack(Move(copy));
    }

    if (error == ErrorCode::NotFound) {
        Log::Warning(LogEnginePlume, "Plume channel {What}: the channel has no variable '{Name}'",
                     what, name);
    } else {
        Log::Warning(LogEnginePlume,
                     "Plume channel {What}: variable '{Name}' is not a {Kind} variable", what, name,
                     PlumeChannelValueKindName(kind));
    }
}

Result<PlumeChannelSlot> FindIn(const PlumeChannelLayout& layout, StringView name,
                                PlumeChannelValueKind kind) noexcept {
    const int32 index = layout.IndexOf(name);
    if (index < 0) {
        return Result<PlumeChannelSlot>::Failure(ErrorCode::NotFound);
    }

    if (!PlumeChannelAccepts(layout.Variables()[static_cast<usize>(index)].type, kind)) {
        return Result<PlumeChannelSlot>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<PlumeChannelSlot>::Success(PlumeChannelSlot{static_cast<uint32>(index)});
}

Result<PlumeChannelData*> Resolve(const PlumeChannelAccessTarget& target) noexcept {
    if (!target.life || target.life->owner == nullptr) {
        return Result<PlumeChannelData*>::Failure(ErrorCode::WrongContext);
    }

    return target.life->owner->ResolveData(target.handler, target.data);
}

} // namespace

Vec3d PlumeChannelAccessContext::Location(World& world) const noexcept {
    if (overrideLocation || owner.Handle().IsNull()) {
        return location;
    }

    auto found = world.With<SceneComponent>(
        owner.Handle(), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    return found ? found.Value() : location;
}

PlumeChannelWriter::PlumeChannelWriter() noexcept : warned_(detail::EnginePlumeAllocator()) {
}

PlumeChannelWriter::PlumeChannelWriter(Allocator& allocator, PlumeChannelAccessTarget target,
                                       PlumeChannelData::WriteSpan span) noexcept
    : allocator_(&allocator), target_(Move(target)), span_(span), warned_(allocator) {
}

PlumeChannelWriter::PlumeChannelWriter(PlumeChannelWriter&& other) noexcept
    : allocator_(other.allocator_), target_(Move(other.target_)), span_(other.span_),
      warned_(Move(other.warned_)) {
    other.span_ = PlumeChannelData::WriteSpan();
}

PlumeChannelWriter& PlumeChannelWriter::operator=(PlumeChannelWriter&& other) noexcept {
    if (this != &other) {
        allocator_ = other.allocator_;
        target_ = Move(other.target_);
        span_ = other.span_;
        warned_ = Move(other.warned_);
        other.span_ = PlumeChannelData::WriteSpan();
    }

    return *this;
}

int32 PlumeChannelWriter::Num() const noexcept {
    return target_.life ? static_cast<int32>(span_.count) : 0;
}

Result<PlumeChannelData*> PlumeChannelWriter::Data() const noexcept {
    auto data = Resolve(target_);
    if (!data) {
        return data;
    }

    // 소비·프레임 시작 뒤의 자리는 이미 채널로 갔다(PUD581).
    if (!data.Value()->IsCurrent(span_)) {
        return Result<PlumeChannelData*>::Failure(ErrorCode::StaleHandle);
    }

    return data;
}

Result<PlumeChannelSlot> PlumeChannelWriter::Find(StringView name,
                                                  PlumeChannelValueKind kind) const noexcept {
    auto data = Data();
    if (!data) {
        return Result<PlumeChannelSlot>::Failure(data.Error());
    }

    return FindIn(data.Value()->Layout(), name, kind);
}

Result<void> PlumeChannelWriter::Write(PlumeChannelSlot slot, int32 index,
                                       PlumeChannelValueKind kind, const void* values) noexcept {
    auto data = Data();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    if (index < 0 || static_cast<usize>(index) >= span_.count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeChannelLayout& layout = data.Value()->Layout();
    if (slot.variable >= layout.Variables().Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!PlumeChannelAccepts(layout.Variables()[slot.variable].type, kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    uint8* at = data.Value()->PendingElement(span_, slot, static_cast<usize>(index));
    platform::MemoryCopy(at, values, KindBytes(kind));
    return Result<void>::Success();
}

Result<void> PlumeChannelWriter::WriteNamed(StringView name, int32 index,
                                            PlumeChannelValueKind kind,
                                            const void* values) noexcept {
    auto slot = Find(name, kind);
    if (!slot) {
        if (slot.Error() == ErrorCode::NotFound || slot.Error() == ErrorCode::TypeMismatch) {
            WarnName(allocator_, warned_, name, slot.Error(), kind, "write");
        }

        return Result<void>::Failure(slot.Error());
    }

    return Write(slot.Value(), index, kind, values);
}

Result<void> PlumeChannelWriter::SetFloat(PlumeChannelSlot slot, int32 index,
                                          double value) noexcept {
    return Write(slot, index, PlumeChannelValueKind::Float, &value);
}

Result<void> PlumeChannelWriter::SetVec2(PlumeChannelSlot slot, int32 index,
                                         const Vec2d& value) noexcept {
    const double values[2] = {value.x, value.y};
    return Write(slot, index, PlumeChannelValueKind::Vec2, values);
}

Result<void> PlumeChannelWriter::SetVec3(PlumeChannelSlot slot, int32 index,
                                         const Vec3d& value) noexcept {
    const double values[3] = {value.x, value.y, value.z};
    return Write(slot, index, PlumeChannelValueKind::Vec3, values);
}

Result<void> PlumeChannelWriter::SetVec4(PlumeChannelSlot slot, int32 index,
                                         const Vec4d& value) noexcept {
    const double values[4] = {value.x, value.y, value.z, value.w};
    return Write(slot, index, PlumeChannelValueKind::Vec4, values);
}

Result<void> PlumeChannelWriter::SetQuat(PlumeChannelSlot slot, int32 index,
                                         const Quatd& value) noexcept {
    const double values[4] = {value.x, value.y, value.z, value.w};
    return Write(slot, index, PlumeChannelValueKind::Quat, values);
}

Result<void> PlumeChannelWriter::SetColor(PlumeChannelSlot slot, int32 index,
                                          const LinearColor& value) noexcept {
    const float values[4] = {value.r, value.g, value.b, value.a};
    return Write(slot, index, PlumeChannelValueKind::Color, values);
}

Result<void> PlumeChannelWriter::SetInt(PlumeChannelSlot slot, int32 index, int32 value) noexcept {
    return Write(slot, index, PlumeChannelValueKind::Int, &value);
}

Result<void> PlumeChannelWriter::SetBool(PlumeChannelSlot slot, int32 index, bool value) noexcept {
    const int32 stored = value ? 1 : 0;
    return Write(slot, index, PlumeChannelValueKind::Bool, &stored);
}

Result<void> PlumeChannelWriter::SetId(PlumeChannelSlot slot, int32 index,
                                       const PlumeParticleId& value) noexcept {
    const int32 values[2] = {value.index, value.acquireTag};
    return Write(slot, index, PlumeChannelValueKind::Id, values);
}

Result<void> PlumeChannelWriter::SetPosition(PlumeChannelSlot slot, int32 index,
                                             const Vec3d& value) noexcept {
    const double values[3] = {value.x, value.y, value.z};
    return Write(slot, index, PlumeChannelValueKind::Position, values);
}

Result<void> PlumeChannelWriter::SetFloat(StringView name, int32 index, double value) noexcept {
    return WriteNamed(name, index, PlumeChannelValueKind::Float, &value);
}

Result<void> PlumeChannelWriter::SetVec2(StringView name, int32 index,
                                         const Vec2d& value) noexcept {
    const double values[2] = {value.x, value.y};
    return WriteNamed(name, index, PlumeChannelValueKind::Vec2, values);
}

Result<void> PlumeChannelWriter::SetVec3(StringView name, int32 index,
                                         const Vec3d& value) noexcept {
    const double values[3] = {value.x, value.y, value.z};
    return WriteNamed(name, index, PlumeChannelValueKind::Vec3, values);
}

Result<void> PlumeChannelWriter::SetVec4(StringView name, int32 index,
                                         const Vec4d& value) noexcept {
    const double values[4] = {value.x, value.y, value.z, value.w};
    return WriteNamed(name, index, PlumeChannelValueKind::Vec4, values);
}

Result<void> PlumeChannelWriter::SetQuat(StringView name, int32 index,
                                         const Quatd& value) noexcept {
    const double values[4] = {value.x, value.y, value.z, value.w};
    return WriteNamed(name, index, PlumeChannelValueKind::Quat, values);
}

Result<void> PlumeChannelWriter::SetColor(StringView name, int32 index,
                                          const LinearColor& value) noexcept {
    const float values[4] = {value.r, value.g, value.b, value.a};
    return WriteNamed(name, index, PlumeChannelValueKind::Color, values);
}

Result<void> PlumeChannelWriter::SetInt(StringView name, int32 index, int32 value) noexcept {
    return WriteNamed(name, index, PlumeChannelValueKind::Int, &value);
}

Result<void> PlumeChannelWriter::SetBool(StringView name, int32 index, bool value) noexcept {
    const int32 stored = value ? 1 : 0;
    return WriteNamed(name, index, PlumeChannelValueKind::Bool, &stored);
}

Result<void> PlumeChannelWriter::SetId(StringView name, int32 index,
                                       const PlumeParticleId& value) noexcept {
    const int32 values[2] = {value.index, value.acquireTag};
    return WriteNamed(name, index, PlumeChannelValueKind::Id, values);
}

Result<void> PlumeChannelWriter::SetPosition(StringView name, int32 index,
                                             const Vec3d& value) noexcept {
    const double values[3] = {value.x, value.y, value.z};
    return WriteNamed(name, index, PlumeChannelValueKind::Position, values);
}

PlumeChannelReader::PlumeChannelReader() noexcept : warned_(detail::EnginePlumeAllocator()) {
}

PlumeChannelReader::PlumeChannelReader(Allocator& allocator, PlumeChannelAccessTarget target,
                                       bool previousFrame) noexcept
    : allocator_(&allocator), target_(Move(target)), previousFrame_(previousFrame),
      warned_(allocator) {
}

PlumeChannelReader::PlumeChannelReader(PlumeChannelReader&& other) noexcept
    : allocator_(other.allocator_), target_(Move(other.target_)),
      previousFrame_(other.previousFrame_), warned_(Move(other.warned_)),
      snapshot_(Move(other.snapshot_)) {
}

PlumeChannelReader& PlumeChannelReader::operator=(PlumeChannelReader&& other) noexcept {
    if (this != &other) {
        allocator_ = other.allocator_;
        target_ = Move(other.target_);
        previousFrame_ = other.previousFrame_;
        warned_ = Move(other.warned_);
        snapshot_ = Move(other.snapshot_);
    }

    return *this;
}

Result<const PlumeChannelStore*> PlumeChannelReader::Store() const noexcept {
    if (snapshot_.HasValue()) {
        return Result<const PlumeChannelStore*>::Success(snapshot_.TryGet());
    }

    auto data = Resolve(target_);
    if (!data) {
        return Result<const PlumeChannelStore*>::Failure(data.Error());
    }

    const PlumeChannelData& value = *data.Value();
    return Result<const PlumeChannelStore*>::Success(&value.Game(previousFrame_));
}

int32 PlumeChannelReader::Num() const noexcept {
    auto store = Store();
    return store ? static_cast<int32>(store.Value()->Count()) : 0;
}

bool PlumeChannelReader::PreviousFrame() const noexcept {
    return previousFrame_;
}

Result<PlumeChannelSlot> PlumeChannelReader::Find(StringView name,
                                                  PlumeChannelValueKind kind) const noexcept {
    auto store = Store();
    if (!store) {
        return Result<PlumeChannelSlot>::Failure(store.Error());
    }

    return FindIn(store.Value()->Layout(), name, kind);
}

Result<PlumeChannelReader> PlumeChannelReader::Snapshot(int32 first, int32 count) const noexcept {
    using Out = Result<PlumeChannelReader>;
    auto store = Store();
    if (!store) {
        return Out::Failure(store.Error());
    }

    const PlumeChannelStore& from = *store.Value();
    if (first < 0 || count < 0 ||
        static_cast<usize>(first) + static_cast<usize>(count) > from.Count()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = allocator_ != nullptr ? *allocator_ : detail::EnginePlumeAllocator();
    PlumeChannelStore copy(allocator, from.LayoutRef());
    if (auto appended = copy.TryAppend(from, static_cast<usize>(first), static_cast<usize>(count));
        !appended) {
        return Out::Failure(appended.Error());
    }

    PlumeChannelReader made(allocator, PlumeChannelAccessTarget{}, false);
    made.snapshot_.Emplace(Move(copy));
    return Out::Success(Move(made));
}

Result<void> PlumeChannelReader::Read(PlumeChannelSlot slot, int32 index,
                                      PlumeChannelValueKind kind, void* values) const noexcept {
    auto store = Store();
    if (!store) {
        return Result<void>::Failure(store.Error());
    }

    const PlumeChannelStore& from = *store.Value();
    if (index < 0 || static_cast<usize>(index) >= from.Count()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeChannelLayout& layout = from.Layout();
    if (slot.variable >= layout.Variables().Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!PlumeChannelAccepts(layout.Variables()[slot.variable].type, kind)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    platform::MemoryCopy(values, from.Element(slot, static_cast<usize>(index)), KindBytes(kind));
    return Result<void>::Success();
}

Result<void> PlumeChannelReader::ReadNamed(StringView name, int32 index, PlumeChannelValueKind kind,
                                           void* values) noexcept {
    auto slot = Find(name, kind);
    if (!slot) {
        if (slot.Error() == ErrorCode::NotFound || slot.Error() == ErrorCode::TypeMismatch) {
            WarnName(allocator_, warned_, name, slot.Error(), kind, "read");
        }

        return Result<void>::Failure(slot.Error());
    }

    return Read(slot.Value(), index, kind, values);
}

namespace {

// 읽은 성분에서 값을 만든다.
template <class T>
Result<T> Made(const Result<void>& read, const T& value) noexcept {
    if (!read) {
        return Result<T>::Failure(read.Error());
    }

    return Result<T>::Success(value);
}

} // namespace

Result<double> PlumeChannelReader::GetFloat(PlumeChannelSlot slot, int32 index) const noexcept {
    double values[1] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Float, values);
    return Made(read, static_cast<double>(values[0]));
}

Result<Vec2d> PlumeChannelReader::GetVec2(PlumeChannelSlot slot, int32 index) const noexcept {
    double values[2] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Vec2, values);
    return Made(read, Vec2d(values[0], values[1]));
}

Result<Vec3d> PlumeChannelReader::GetVec3(PlumeChannelSlot slot, int32 index) const noexcept {
    double values[3] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Vec3, values);
    return Made(read, Vec3d(values[0], values[1], values[2]));
}

Result<Vec4d> PlumeChannelReader::GetVec4(PlumeChannelSlot slot, int32 index) const noexcept {
    double values[4] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Vec4, values);
    return Made(read, Vec4d(values[0], values[1], values[2], values[3]));
}

Result<Quatd> PlumeChannelReader::GetQuat(PlumeChannelSlot slot, int32 index) const noexcept {
    double values[4] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Quat, values);
    return Made(read, Quatd(values[0], values[1], values[2], values[3]));
}

Result<LinearColor> PlumeChannelReader::GetColor(PlumeChannelSlot slot,
                                                 int32 index) const noexcept {
    float values[4] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Color, values);
    return Made(read, LinearColor(values[0], values[1], values[2], values[3]));
}

Result<int32> PlumeChannelReader::GetInt(PlumeChannelSlot slot, int32 index) const noexcept {
    int32 values[1] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Int, values);
    return Made(read, static_cast<int32>(values[0]));
}

Result<bool> PlumeChannelReader::GetBool(PlumeChannelSlot slot, int32 index) const noexcept {
    int32 values[1] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Bool, values);
    return Made(read, static_cast<bool>(values[0] != 0));
}

Result<PlumeParticleId> PlumeChannelReader::GetId(PlumeChannelSlot slot,
                                                  int32 index) const noexcept {
    int32 values[2] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Id, values);
    PlumeParticleId id;
    id.index = values[0];
    id.acquireTag = values[1];
    return Made(read, id);
}

Result<Vec3d> PlumeChannelReader::GetPosition(PlumeChannelSlot slot, int32 index) const noexcept {
    double values[3] = {};
    auto read = Read(slot, index, PlumeChannelValueKind::Position, values);
    return Made(read, Vec3d(values[0], values[1], values[2]));
}

Result<double> PlumeChannelReader::GetFloat(StringView name, int32 index) noexcept {
    double values[1] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Float, values);
    return Made(read, static_cast<double>(values[0]));
}

Result<Vec2d> PlumeChannelReader::GetVec2(StringView name, int32 index) noexcept {
    double values[2] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Vec2, values);
    return Made(read, Vec2d(values[0], values[1]));
}

Result<Vec3d> PlumeChannelReader::GetVec3(StringView name, int32 index) noexcept {
    double values[3] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Vec3, values);
    return Made(read, Vec3d(values[0], values[1], values[2]));
}

Result<Vec4d> PlumeChannelReader::GetVec4(StringView name, int32 index) noexcept {
    double values[4] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Vec4, values);
    return Made(read, Vec4d(values[0], values[1], values[2], values[3]));
}

Result<Quatd> PlumeChannelReader::GetQuat(StringView name, int32 index) noexcept {
    double values[4] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Quat, values);
    return Made(read, Quatd(values[0], values[1], values[2], values[3]));
}

Result<LinearColor> PlumeChannelReader::GetColor(StringView name, int32 index) noexcept {
    float values[4] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Color, values);
    return Made(read, LinearColor(values[0], values[1], values[2], values[3]));
}

Result<int32> PlumeChannelReader::GetInt(StringView name, int32 index) noexcept {
    int32 values[1] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Int, values);
    return Made(read, static_cast<int32>(values[0]));
}

Result<bool> PlumeChannelReader::GetBool(StringView name, int32 index) noexcept {
    int32 values[1] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Bool, values);
    return Made(read, static_cast<bool>(values[0] != 0));
}

Result<PlumeParticleId> PlumeChannelReader::GetId(StringView name, int32 index) noexcept {
    int32 values[2] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Id, values);
    PlumeParticleId id;
    id.index = values[0];
    id.acquireTag = values[1];
    return Made(read, id);
}

Result<Vec3d> PlumeChannelReader::GetPosition(StringView name, int32 index) noexcept {
    double values[3] = {};
    auto read = ReadNamed(name, index, PlumeChannelValueKind::Position, values);
    return Made(read, Vec3d(values[0], values[1], values[2]));
}

} // namespace rocks
