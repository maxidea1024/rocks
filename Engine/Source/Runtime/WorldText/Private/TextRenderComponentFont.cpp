// 월드 글자의 등록과 글꼴 읽기다(Docs/Design/Font 18.6절).
#include "TextFontShared.h"
#include "TextRenderContent.h"
#include "TextRenderDrawnMesh.h"
#include "WorldTextLog.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Font/Font.generated.h>
#include <Platform/Atomics.h>
#include <World/World.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>
#include <WorldText/TextRenderSubsystem.h>

namespace rocks {

Result<void> TextRenderComponent::SetFont(const SoftObjectRef<Font>& font) noexcept {
    if (auto valid = font.Validate(); !valid) {
        return valid;
    }

    return AssignFont(font);
}

bool TextRenderComponent::IsReadyToStart() const noexcept {
    return !IsFontPending() && MeshComponent::IsReadyToStart();
}

bool TextRenderComponent::IsFontPending() const noexcept {
    const auto* const loader =
        HasWorld() ? GetWorld().GetSubsystem<ComponentAssetLoader>() : nullptr;
    return loader != nullptr && loader->IsPending(Handle(), ComponentTextFontAssetSlot);
}

TextRenderFontState TextRenderComponent::FontState() const noexcept {
    return loadedFont_ && !font_.IsNull() && !IsFontPending() ? loadedFont_->state
                                                              : TextRenderFontState::Unread;
}

void TextRenderComponent::ReportFontState() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (auto* const texts = GetWorld().GetSubsystem<TextRenderSubsystem>()) {
        texts->FontStateChanged().Broadcast(Handle(), FontState());
    }
#endif
}

Result<void> TextRenderComponent::OnRegister() noexcept {
    // 등록 밖에서 바뀐 값과 World의 언어로 다시 놓는다.
    contentStale_ = true;
    refreshRequested_ = false;
    InvalidateBounds();
    if (auto registered = MeshComponent::OnRegister(); !registered) {
        return registered;
    }

    if (auto* const texts = GetWorld().GetSubsystem<TextRenderSubsystem>()) {
        if (auto added = texts->Add(Handle()); !added) {
            Log::Warning(LogWorldText,
                         "Text render component #{Slot} will not follow language changes: {Error}",
                         Handle().slot, ErrorCodeName(added.Error()));
        }
    }

    // 부탁했으면 다 읽었을 때 알린다.
    if (!RequestFont()) {
        ReportFontState();
    }

    return Result<void>::Success();
}

void TextRenderComponent::OnUnregister() noexcept {
    ReleaseFont();
    if (HasWorld()) {
        if (auto* const texts = GetWorld().GetSubsystem<TextRenderSubsystem>()) {
            texts->Remove(Handle());
        }
    }

    loadedFont_.Reset();
    ReleasePages();
    drawn_.Reset();
    contentStale_ = true;
    refreshRequested_ = false;
    InvalidateBounds();
    MeshComponent::OnUnregister();
}

void TextRenderComponent::OnFontAssigned() noexcept {
    if (!IsRegistered()) {
        return;
    }

    ReleaseFont();
    // 새 글꼴을 기다리는 동안은 앞 글꼴로 그린다.
    if (!RequestFont() && loadedFont_) {
        loadedFont_.Reset();
        InvalidateContent();
    }

    ReportFontState();
}

bool TextRenderComponent::RequestFont() noexcept {
    if (font_.IsNull()) {
        return false;
    }

    auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 한 번만 남긴다(엔진 런타임 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogWorldText,
                         "Font {Asset} is not loaded: the world has no ComponentAssetLoader bound "
                         "to an AssetManager",
                         font_.asset);
        }

        return false;
    }

    if (font_.objectPath.ByteCount() != 0) {
        Log::Warning(LogWorldText, "Font {Asset} is not loaded: sub-object paths are not supported",
                     font_.asset);
        return false;
    }

    const auto requested = loader->Request(Handle(), ComponentTextFontAssetSlot, font_.asset,
                                           GeneratedType<Font>::Id(), &OnFontReady);
    if (!requested) {
        Log::Warning(LogWorldText, "Font {Asset} could not be requested: {Error}", font_.asset,
                     ErrorCodeName(requested.Error()));
        return false;
    }

    return true;
}

void TextRenderComponent::ReleaseFont() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentTextFontAssetSlot);
    }
}

void TextRenderComponent::OnFontReady(const ComponentAssetReady& ready) noexcept {
    // 에셋 객체와 World 객체는 쥐는 범위가 겹치지 않게 차례로 다룬다(엔진 런타임 33.4절).
    auto read = detail::ReadTextFont(ready);
    if (!read && ready.refreshed) {
        ready.loader->KeepCurrentVersion(ready, read.Error());
        return;
    }

    (void)ready.world->With<TextRenderComponent>(
        ready.component, [&](TextRenderComponent& component) noexcept {
            if (read) {
                component.loadedFont_ = Move(read.Value());
            } else {
                Log::Warning(LogWorldText, "Font {Asset} failed to load: {Error}", ready.asset,
                             ErrorCodeName(read.Error()));
                component.loadedFont_.Reset();
            }

            component.InvalidateContent();
            component.ReportFontState();
        });
}

} // namespace rocks
