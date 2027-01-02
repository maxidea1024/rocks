#include <EnginePlume/Script/PlumeChannelListener.h>
#include <EnginePlume/Script/PlumeChannelScriptReader.h>
#include <EnginePlume/Script/PlumeChannelScriptWriter.h>

#include <Core/Move.h>

// Sparks 효과 채널 writer·reader·listener다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.9절). 일은 C++ writer·reader가 한다(Warning 포함).
namespace rocks {

namespace {

template <class T>
Optional<T> Got(const Result<T>& value) noexcept {
    return value ? Optional<T>(value.Value()) : Optional<T>();
}

} // namespace

PlumeChannelScriptWriter::PlumeChannelScriptWriter(Allocator&) noexcept {
}

PlumeChannelScriptWriter::~PlumeChannelScriptWriter() noexcept = default;

void PlumeChannelScriptWriter::Adopt(PlumeChannelWriter writer) noexcept {
    writer_ = Move(writer);
}

int32 PlumeChannelScriptWriter::Num() const noexcept {
    return writer_.Num();
}

bool PlumeChannelScriptWriter::SetFloat(StringView name, int32 index, double value) noexcept {
    return writer_.SetFloat(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetVec2(StringView name, int32 index, Vec2d value) noexcept {
    return writer_.SetVec2(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetVec3(StringView name, int32 index, Vec3d value) noexcept {
    return writer_.SetVec3(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetVec4(StringView name, int32 index, Vec4d value) noexcept {
    return writer_.SetVec4(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetQuat(StringView name, int32 index, Quatd value) noexcept {
    return writer_.SetQuat(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetColor(StringView name, int32 index, LinearColor value) noexcept {
    return writer_.SetColor(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetInt(StringView name, int32 index, int32 value) noexcept {
    return writer_.SetInt(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetBool(StringView name, int32 index, bool value) noexcept {
    return writer_.SetBool(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetPosition(StringView name, int32 index, Vec3d value) noexcept {
    return writer_.SetPosition(name, index, value).IsOk();
}

bool PlumeChannelScriptWriter::SetId(StringView name, int32 index, PlumeParticleId value) noexcept {
    return writer_.SetId(name, index, value).IsOk();
}

PlumeChannelScriptReader::PlumeChannelScriptReader(Allocator&) noexcept {
}

PlumeChannelScriptReader::~PlumeChannelScriptReader() noexcept = default;

void PlumeChannelScriptReader::Adopt(PlumeChannelReader reader) noexcept {
    reader_ = Move(reader);
}

int32 PlumeChannelScriptReader::Num() const noexcept {
    return reader_.Num();
}

Optional<double> PlumeChannelScriptReader::GetFloat(StringView name, int32 index) noexcept {
    return Got(reader_.GetFloat(name, index));
}

Optional<Vec2d> PlumeChannelScriptReader::GetVec2(StringView name, int32 index) noexcept {
    return Got(reader_.GetVec2(name, index));
}

Optional<Vec3d> PlumeChannelScriptReader::GetVec3(StringView name, int32 index) noexcept {
    return Got(reader_.GetVec3(name, index));
}

Optional<Vec4d> PlumeChannelScriptReader::GetVec4(StringView name, int32 index) noexcept {
    return Got(reader_.GetVec4(name, index));
}

Optional<Quatd> PlumeChannelScriptReader::GetQuat(StringView name, int32 index) noexcept {
    return Got(reader_.GetQuat(name, index));
}

Optional<LinearColor> PlumeChannelScriptReader::GetColor(StringView name, int32 index) noexcept {
    return Got(reader_.GetColor(name, index));
}

Optional<int32> PlumeChannelScriptReader::GetInt(StringView name, int32 index) noexcept {
    return Got(reader_.GetInt(name, index));
}

Optional<bool> PlumeChannelScriptReader::GetBool(StringView name, int32 index) noexcept {
    return Got(reader_.GetBool(name, index));
}

Optional<Vec3d> PlumeChannelScriptReader::GetPosition(StringView name, int32 index) noexcept {
    return Got(reader_.GetPosition(name, index));
}

Optional<PlumeParticleId> PlumeChannelScriptReader::GetId(StringView name, int32 index) noexcept {
    return Got(reader_.GetId(name, index));
}

PlumeChannelListener::PlumeChannelListener(Allocator& allocator) noexcept : received(allocator) {
}

PlumeChannelListener::~PlumeChannelListener() noexcept = default;

} // namespace rocks
