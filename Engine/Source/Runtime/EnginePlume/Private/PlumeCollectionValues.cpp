#include <EnginePlume/PlumeCollectionValues.h>

#include <EnginePlume/PlumeCollectionValues.generated.h>
#include <Plume/PlumeParameterCollection.generated.h>

namespace rocks {

namespace {

// 저장소 Get을 Sparks 값으로 바꾼다(없는 이름·타입 다름은 저장소가 이름마다 한 번 Warning).
template <class T>
Optional<T> ReadValue(const Result<T>& read) noexcept {
    return read ? Optional<T>(read.Value()) : Optional<T>();
}

} // namespace

PlumeCollectionValues::PlumeCollectionValues(Allocator&) noexcept {
}

PlumeCollectionValues::~PlumeCollectionValues() noexcept = default;

bool PlumeCollectionValues::SetBool(StringView name, bool value) noexcept {
    return store_ && store_->SetBool(name, value).IsOk();
}

bool PlumeCollectionValues::SetFloat(StringView name, float value) noexcept {
    return store_ && store_->SetFloat(name, value).IsOk();
}

bool PlumeCollectionValues::SetInt(StringView name, int32 value) noexcept {
    return store_ && store_->SetInt(name, value).IsOk();
}

bool PlumeCollectionValues::SetVec2(StringView name, Vec2 value) noexcept {
    return store_ && store_->SetVec2(name, value).IsOk();
}

bool PlumeCollectionValues::SetVec3(StringView name, Vec3 value) noexcept {
    return store_ && store_->SetVec3(name, value).IsOk();
}

bool PlumeCollectionValues::SetVec4(StringView name, Vec4 value) noexcept {
    return store_ && store_->SetVec4(name, value).IsOk();
}

bool PlumeCollectionValues::SetColor(StringView name, LinearColor value) noexcept {
    return store_ && store_->SetColor(name, value).IsOk();
}

bool PlumeCollectionValues::SetQuat(StringView name, Quat value) noexcept {
    return store_ && store_->SetQuat(name, value).IsOk();
}

bool PlumeCollectionValues::SetPosition(StringView name, Vec3d value) noexcept {
    return store_ && store_->SetPosition(name, value).IsOk();
}

Optional<bool> PlumeCollectionValues::GetBool(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetBool(name)) : Optional<bool>();
}

Optional<float> PlumeCollectionValues::GetFloat(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetFloat(name)) : Optional<float>();
}

Optional<int32> PlumeCollectionValues::GetInt(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetInt(name)) : Optional<int32>();
}

Optional<Vec2> PlumeCollectionValues::GetVec2(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetVec2(name)) : Optional<Vec2>();
}

Optional<Vec3> PlumeCollectionValues::GetVec3(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetVec3(name)) : Optional<Vec3>();
}

Optional<Vec4> PlumeCollectionValues::GetVec4(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetVec4(name)) : Optional<Vec4>();
}

Optional<LinearColor> PlumeCollectionValues::GetColor(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetColor(name)) : Optional<LinearColor>();
}

Optional<Quat> PlumeCollectionValues::GetQuat(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetQuat(name)) : Optional<Quat>();
}

Optional<Vec3d> PlumeCollectionValues::GetPosition(StringView name) const noexcept {
    return store_ ? ReadValue(store_->GetPosition(name)) : Optional<Vec3d>();
}

SoftObjectRef<PlumeParameterCollection> PlumeCollectionValues::CollectionAsset() const noexcept {
    // allocator_는 subsystem이 값을 채울 때 둔다(값 객체는 subsystem만 만든다).
    SoftObjectRef<PlumeParameterCollection> reference(*allocator_);
    reference.asset = collection_;
    return reference;
}

} // namespace rocks
