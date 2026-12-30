#include <WorldBody/WorldBodyRegistryBinding.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TemporaryRegistryBinder.h>
#include <Object/TypeRegistry.h>

// 본문을 푸는 임시 Registry의 스크립트 묶음이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절).
namespace rocks {

namespace {

constexpr LogCategory LogWorldBodyBinding{"WorldBody"};
// Guid 표준 문자열 버퍼 크기다(36자 + 여유).
constexpr usize BindingAssetTextBytes = 40;

// 로그에 쓸 에셋 글자다: 이름을 받았으면 그대로, 아니면 Guid를 storage에 쓴다.
StringView BindingAssetText(StringView name, Guid asset, Span<char> storage) noexcept {
    if (!name.IsEmpty()) {
        return name;
    }

    FixedStringBuilder text(storage);
    return text.TryAppendFormat("{}", asset) ? text.View() : StringView("?");
}

} // namespace

WorldBodyRegistryBinding::~WorldBodyRegistryBinding() {
    if (registry_ != nullptr) {
        char storage[BindingAssetTextBytes];
        Log::Fatal(LogWorldBodyBinding,
                   "{Kind} {Asset} body for {Use} left its temporary registry without releasing "
                   "the Sparks runtime",
                   kind_, BindingAssetText(name_, asset_, storage), use_);
    }
}

Result<void> WorldBodyRegistryBinding::Bind(ObjectRegistry& registry) noexcept {
    if (registry_ != nullptr) {
        char storage[BindingAssetTextBytes];
        Log::Error(LogWorldBodyBinding,
                   "{Kind} {Asset} body for {Use} tried to bind a second temporary registry", kind_,
                   BindingAssetText(name_, asset_, storage), use_);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TemporaryRegistryBinder* binder = registry.Types().GetTemporaryRegistryBinder();
    if (binder == nullptr) {
        return Result<void>::Success();
    }

    if (auto bound = binder->Bind(registry); !bound) {
        char storage[BindingAssetTextBytes];
        Log::Error(LogWorldBodyBinding,
                   "{Kind} {Asset} body for {Use} could not bind the Sparks runtime to its "
                   "temporary registry: {Error}",
                   kind_, BindingAssetText(name_, asset_, storage), use_,
                   ErrorCodeName(bound.Error()));
        return bound;
    }

    binder_ = binder;
    registry_ = &registry;
    return Result<void>::Success();
}

void WorldBodyRegistryBinding::Release(bool shutDown) noexcept {
    if (registry_ == nullptr) {
        return;
    }

    if (shutDown) {
        binder_->Release(*registry_);
    } else {
        char storage[BindingAssetTextBytes];
        Log::Error(LogWorldBodyBinding,
                   "{Kind} {Asset} body for {Use} could not shut down its temporary registry; the "
                   "Sparks runtime stays bound to it",
                   kind_, BindingAssetText(name_, asset_, storage), use_);
    }

    binder_ = nullptr;
    registry_ = nullptr;
}

bool WorldBodyNeedsBinding(TypeRegistry& types, Span<const WorldBodyType> rows) noexcept {
    // 걸린 binder가 없으면 훑을 것도 없다.
    if (types.GetTemporaryRegistryBinder() == nullptr) {
        return false;
    }

    for (const WorldBodyType& row : rows) {
        if (NeedsTemporaryRegistryBinder(types, row.type)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
