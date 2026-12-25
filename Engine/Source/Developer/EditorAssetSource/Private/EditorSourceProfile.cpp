#include <AssetCooker/CookConfig.generated.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Move.h>
#include <EditorAssetSource/EditorSourceProfile.h>
#include <Object/ValueCopy.h>
#include <TargetProfiles/TargetProfile.generated.h>

// 에디터 원천 프로필·설정을 만든다(Docs/Design/AssetSystem 22.4절 5 "SP-AS6 연결"·"AS5d 세부").
namespace rocks {

namespace {

bool SourceProfileListed(const Array<String>& names, StringView name) noexcept {
    for (const String& listed : names) {
        if (listed.View() == name) {
            return true;
        }
    }

    return false;
}

// 장치 형식 목록을 검사한다(비지 않음·상한·문법·목록 안 중복·kept 형식과의 중복).
bool SourceProfileFormatsValid(Span<const StringView> formats, const TargetProfile& host,
                               const Array<String>& kept) noexcept {
    if (formats.IsEmpty() || formats.Size() > CookedManifestMaxFormatsPerBackend) {
        return false;
    }

    for (usize at = 0; at < formats.Size(); ++at) {
        if (!IsValidShaderFormatId(formats[at])) {
            return false;
        }

        for (usize earlier = 0; earlier < at; ++earlier) {
            if (formats[earlier] == formats[at]) {
                return false;
            }
        }

        for (const String& backend : kept) {
            const ShaderFormatList* list = host.shaderFormats.Find(backend);
            if (list == nullptr) {
                continue;
            }

            for (const String& format : list->formats) {
                if (format.View() == formats[at]) {
                    return false;
                }
            }
        }
    }

    return true;
}

Result<void> SourceProfileAssignNames(Allocator& allocator, Span<const StringView> names,
                                      Array<String>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(names.Size()); !reserved) {
        return reserved;
    }

    for (const StringView name : names) {
        String copy(allocator);
        if (auto assigned = copy.TryAssign(name); !assigned) {
            return assigned;
        }

        // 위에서 예약했다.
        (void)out.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MakeEditorSourceProfile(const TargetProfile& host, const CookSettings& settings,
                                     StringView deviceBackend,
                                     Span<const StringView> deviceShaderFormats,
                                     TargetProfile& outProfile,
                                     CookSettings& outSettings) noexcept {
    const bool shipped = SourceProfileListed(host.graphicsBackends, deviceBackend);
    const bool preview =
        !shipped && SourceProfileListed(host.previewGraphicsBackends, deviceBackend);
    if (!shipped && !preview) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 미리보기 장치면 graphics backend 형식이 남으므로 그것과도 겹치면 안 된다(전역 중복 규칙).
    const Array<String> none(outProfile.id.GetAllocator());
    if (!SourceProfileFormatsValid(deviceShaderFormats, host,
                                   preview ? host.graphicsBackends : none)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& profileAllocator = outProfile.id.GetAllocator();
    TargetProfile profile(profileAllocator);
    if (auto copied = detail::TryCopyValue(profile, host, profileAllocator); !copied) {
        return copied;
    }

    const StringView device[] = {deviceBackend};
    ShaderFormatList formats(profileAllocator);
    if (auto assigned =
            SourceProfileAssignNames(profileAllocator, deviceShaderFormats, formats.formats);
        !assigned) {
        return assigned;
    }

    if (shipped) {
        if (auto assigned =
                SourceProfileAssignNames(profileAllocator, device, profile.graphicsBackends);
            !assigned) {
            return assigned;
        }

        profile.previewGraphicsBackends.Clear();
        profile.shaderFormats.Clear();
    } else {
        // 빠지는 미리보기 backend의 형식 칸을 지운다(목록에 없는 키는 프로필 규칙 위반).
        for (const String& dropped : host.previewGraphicsBackends) {
            (void)profile.shaderFormats.Erase(dropped);
        }

        if (auto assigned =
                SourceProfileAssignNames(profileAllocator, device, profile.previewGraphicsBackends);
            !assigned) {
            return assigned;
        }
    }

    String key(profileAllocator);
    if (auto assigned = key.TryAssign(deviceBackend); !assigned) {
        return assigned;
    }

    if (auto inserted = profile.shaderFormats.InsertOrAssign(Move(key), Move(formats)); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    Allocator& settingsAllocator = outSettings.renderPaths.GetAllocator();
    CookSettings cook(settingsAllocator);
    if (auto copied = detail::TryCopyValue(cook, settings, settingsAllocator); !copied) {
        return copied;
    }

    bool layered = false;
    for (const String& path : settings.renderPaths) {
        layered = layered || path.View() == EditorSourceLayeredRenderPaths[2];
    }

    const Span<const StringView> paths =
        layered ? Span<const StringView>(EditorSourceLayeredRenderPaths)
                : Span<const StringView>(EditorSourceRenderPaths);
    if (auto assigned = SourceProfileAssignNames(settingsAllocator, paths, cook.renderPaths);
        !assigned) {
        return assigned;
    }

    outProfile = Move(profile);
    outSettings = Move(cook);
    return Result<void>::Success();
}

} // namespace rocks
