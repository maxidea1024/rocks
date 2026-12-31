#include <TargetProfiles/TargetProfile.generated.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/Name.h>
#include <HostConfig/HostSettings.h>
#include <Meta/GeneratedType.h>
#include <Object/TypeRegistry.h>
#include <ReflectionText/TextJson.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks {

namespace {

using reflection_text::AssignmentTarget;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostics;

// bulk 정렬 범위다(쿠킹 패키지 writer와 같다 — PackageWriteOptions).
constexpr uint32 ProfileBulkAlignmentMin = 8;
constexpr uint32 ProfileBulkAlignmentMax = 65536;
constexpr StringView ProfileJsonExtension = ".json5";

Result<void> ProfileFail(TargetProfileFailure* failure, TargetProfileFile file,
                         TargetProfileField field, ErrorCode error, uint32 index = 0) noexcept {
    if (failure != nullptr) {
        failure->code = error == ErrorCode::InvalidArgument ? AssetDiagnosticCode::InvalidSetting
                                                            : AssetDiagnosticCode::None;
        failure->error = error;
        failure->file = file;
        failure->field = field;
        failure->index = index;
    }

    return Result<void>::Failure(error);
}

bool IsProfileIdCharacter(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

bool IsValidProfileId(StringView id) noexcept {
    if (id.IsEmpty() || id.ByteCount() > TargetProfileIdMaxBytes) {
        return false;
    }

    for (usize index = 0; index < id.ByteCount(); ++index) {
        if (!IsProfileIdCharacter(id.Data()[index])) {
            return false;
        }
    }

    return true;
}

// 프로파일 폴더 훑기의 상태다.
struct ProfileIds {
    Array<String>* ids = nullptr;
    Result<void> kept = Result<void>::Success();
};

bool CollectProfileId(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& collected = *static_cast<ProfileIds*>(context);
    const StringView name(entry.name, entry.nameBytes);
    const usize extension = ProfileJsonExtension.ByteCount();
    if (entry.info.type != platform::FileType::File || name.ByteCount() <= extension) {
        return true;
    }

    const usize idBytes = name.ByteCount() - extension;
    const StringView id(name.Data(), idBytes);
    if (StringView(name.Data() + idBytes, extension) != ProfileJsonExtension ||
        !IsValidProfileId(id)) {
        return true;
    }

    String copy(collected.ids->GetAllocator());
    collected.kept = copy.TryAssign(id);
    if (collected.kept) {
        collected.kept = collected.ids->TryPushBack(Move(copy));
    }

    return static_cast<bool>(collected.kept);
}

bool IsValidProfileBulkAlignment(uint32 alignment) noexcept {
    return alignment == 0 ||
           (alignment >= ProfileBulkAlignmentMin && alignment <= ProfileBulkAlignmentMax &&
            (alignment & (alignment - 1)) == 0);
}

// 그룹 품질 등급 상한의 "없음" 값이다(UE MaxLODSize_Low…Epic 기본 -1).
constexpr int32 QualityMaxSizeUnset = -1;

// 텍스처 LOD 그룹 검증이다(12.14절).
Result<void> CheckLodGroups(const TargetProfile& profile, TargetProfileFailure* failure) noexcept {
    for (const auto& entry : profile.textureLodGroups) {
        const TextureLodGroup& group = entry.value;
        // 품질 등급 상한은 없음(-1) 또는 0 이상이다(AssetSystem 21.1 7 — UE는 다른 음수를
        // uint32로 읽어 뜻 없는 상한이 되므로 거부한다).
        const bool qualityValid = group.maxLodSizeLow >= QualityMaxSizeUnset &&
                                  group.maxLodSizeMedium >= QualityMaxSizeUnset &&
                                  group.maxLodSizeHigh >= QualityMaxSizeUnset &&
                                  group.maxLodSizeEpic >= QualityMaxSizeUnset;
        const TextureMipGenSettings mipGen = group.mipGenSettings;
        const bool valid = group.minLodSize >= 0 && group.maxLodSize >= 0 && group.maxAniso >= 0 &&
                           group.minLodSize <= group.maxLodSize &&
                           // 선택 mip 칸(AssetSystem 21.1 7)은 음수가 아니다.
                           group.optionalLodBias >= 0 && group.optionalMaxLodSize >= 0 &&
                           qualityValid &&
                           // 그룹 값은 FromTextureGroup이 될 수 없다. LeaveExistingMips는
                           // 구현이다(12.18 TP5a). Sharpen·Blur는 구현, Angular는 Cube가 아니면
                           // 빌드가 SimpleAverage로 바꾸고 Cube는 Angular 필터다(12.18 TP1·TP6 —
                           // UE TextureLODSettings.cpp 409–417). mipLoadOptions OnlyFirstMip은
                           // 쿠킹이 단일 mip으로 만든다(AssetSystem 12.5.1절 7 SC2).
                           mipGen != TextureMipGenSettings::FromTextureGroup;
        if (!valid) {
            return ProfileFail(failure, TargetProfileFile::None,
                               TargetProfileField::TextureLodGroup, ErrorCode::InvalidArgument,
                               static_cast<uint32>(entry.key));
        }
    }

    return Result<void>::Success();
}

// 메시 LOD 그룹 검증이다(Docs/Design/MeshAnimationAssets 5.8.1절). 테이블의 키는 byte로 견주므로
// 대소문자만 다른 이름이 두 항목이 된다. 메시의 그룹 이름은 대소문자를 가리지 않아 어느 것인지 알
// 수 없으므로 거부한다.
Result<void> CheckMeshLodGroups(const TargetProfile& profile,
                                TargetProfileFailure* failure) noexcept {
    uint32 index = 0;
    for (const auto& entry : profile.meshLodGroups) {
        const StringView name = entry.key.View();
        if (NameTextEquals(name, StringView()) || &entry.value != FindMeshLodGroup(profile, name) ||
            !IsMeshLodGroupValid(entry.value)) {
            return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::MeshLodGroup,
                               ErrorCode::InvalidArgument, index);
        }

        ++index;
    }

    return Result<void>::Success();
}

// 오디오 쿠킹 칸 검증이다(Docs/Design/AudioSystem 3.39.1절): rate는 0 또는 범위 안, 배수는 유한하고
// 0 이상이다(index = AudioCookFieldIndex).
static_assert(static_cast<uint32>(AudioCookFieldIndex::MinSampleRate) -
                      static_cast<uint32>(AudioCookFieldIndex::MaxSampleRate) + 1 ==
                  5,
              "AudioCookFieldIndex rate entries must stay contiguous from Max to Min");
Result<void> CheckAudioCook(const TargetProfile& profile, TargetProfileFailure* failure) noexcept {
    const AudioCookOverrides& audio = profile.audioCook;
    const uint32 rates[] = {audio.maxSampleRate, audio.highSampleRate, audio.mediumSampleRate,
                            audio.lowSampleRate, audio.minSampleRate};
    constexpr uint32 FirstRateField = static_cast<uint32>(AudioCookFieldIndex::MaxSampleRate);
    for (uint32 index = 0; index < sizeof(rates) / sizeof(rates[0]); ++index) {
        const uint32 rate = rates[index];
        if (rate != 0 && (rate < AudioCookMinSampleRate || rate > AudioCookMaxSampleRate)) {
            return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::AudioCook,
                               ErrorCode::InvalidArgument, FirstRateField + index);
        }
    }

    constexpr uint32 ModifierField =
        static_cast<uint32>(AudioCookFieldIndex::CompressionQualityModifier);
    const float modifier = audio.compressionQualityModifier;
    if (!math::IsFinite(modifier) || modifier < 0.0f) {
        return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::AudioCook,
                           ErrorCode::InvalidArgument, ModifierField);
    }

    return Result<void>::Success();
}

// 다층 표면 예산 검증이다(LayeredSurface 8.4절). 번역기는 범위로 자르지만(UE와 같다) 설정 실수는
// 여기서 알린다.
Result<void> CheckLayeredBudget(const TargetProfile& profile,
                                TargetProfileFailure* failure) noexcept {
    const ShaderSettings& settings = profile.shaderSettings;
    const bool bytes = settings.layeredBytesPerPixel >= LayeredMinBytesPerPixel &&
                       settings.layeredBytesPerPixel <= LayeredMaxBytesPerPixel;
    const bool closures = settings.layeredClosuresPerPixel >= 1 &&
                          settings.layeredClosuresPerPixel <= LayeredMaxClosuresPerPixel;
    if (!bytes || !closures) {
        return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::LayeredBudget,
                           ErrorCode::InvalidArgument, bytes ? 1u : 0u);
    }

    return Result<void>::Success();
}

// 메시 거리장 설정 검증이다(Renderer 37.5a절).
Result<void> CheckMeshDistanceFields(const TargetProfile& profile,
                                     TargetProfileFailure* failure) noexcept {
    const MeshDistanceFieldSettings& settings = profile.meshDistanceFields;
    const bool resolution = settings.maxMeshResolution >= MeshDistanceFieldMinResolution &&
                            settings.maxMeshResolution <= MeshDistanceFieldMaxResolution;
    const bool density =
        settings.voxelDensity > 0.0f && settings.voxelDensity <= MeshDistanceFieldMaxVoxelDensity;
    if (!resolution || !density) {
        return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::MeshDistanceFields,
                           ErrorCode::InvalidArgument, resolution ? 1u : 0u);
    }

    return Result<void>::Success();
}

// 셰이더 칸 구조 검증이다(10.3절 1항 — 형식 정의 대조는 비에셋 산출물 단계가 한다). backend
// 번호는 graphicsBackends 뒤 previewGraphicsBackends로 이어 센다(Renderer 31.10절 RS8c2).
Result<void> CheckShaderFields(const TargetProfile& profile,
                               TargetProfileFailure* failure) noexcept {
    const Array<String>& backends = profile.graphicsBackends;
    const Array<String>& previews = profile.previewGraphicsBackends;
    auto fail = [&](TargetProfileField field, usize index) noexcept {
        return ProfileFail(failure, TargetProfileFile::None, field, ErrorCode::InvalidArgument,
                           static_cast<uint32>(index));
    };
    // 셰이더 없는 프로파일은 미리보기 목록과 형식 Map도 빈다.
    if (backends.IsEmpty()) {
        if (!previews.IsEmpty()) {
            return fail(TargetProfileField::PreviewGraphicsBackends, 0);
        }

        return profile.shaderFormats.IsEmpty() ? Result<void>::Success()
                                               : fail(TargetProfileField::ShaderFormats, 0);
    }

    if (backends.Size() > CookedManifestMaxBackends) {
        return fail(TargetProfileField::GraphicsBackends, CookedManifestMaxBackends);
    }

    for (usize index = 0; index < backends.Size(); ++index) {
        const StringView name = backends[index].View();
        if (!IsKnownGraphicsBackend(name)) {
            return fail(TargetProfileField::GraphicsBackends, index);
        }

        for (usize other = 0; other < index; ++other) {
            if (backends[other].View() == name) {
                return fail(TargetProfileField::GraphicsBackends, index);
            }
        }
    }

    // 두 목록 합이 매니페스트 상한을 넘으면 상한에 걸린 미리보기 번호다.
    if (backends.Size() + previews.Size() > CookedManifestMaxBackends) {
        return fail(TargetProfileField::PreviewGraphicsBackends,
                    CookedManifestMaxBackends - backends.Size());
    }

    for (usize index = 0; index < previews.Size(); ++index) {
        const StringView name = previews[index].View();
        if (!IsKnownGraphicsBackend(name)) {
            return fail(TargetProfileField::PreviewGraphicsBackends, index);
        }

        bool repeated = false;
        for (usize other = 0; other < index; ++other) {
            repeated = repeated || previews[other].View() == name;
        }

        for (const String& shipped : backends) {
            repeated = repeated || shipped.View() == name;
        }

        if (repeated) {
            return fail(TargetProfileField::PreviewGraphicsBackends, index);
        }
    }

    const usize total = backends.Size() + previews.Size();
    const auto backendAt = [&](usize index) noexcept -> const String& {
        return index < backends.Size() ? backends[index] : previews[index - backends.Size()];
    };
    // 목록에 없는 backend 키(Map 순서의 번호).
    usize key = 0;
    for (const auto& entry : profile.shaderFormats) {
        bool listed = false;
        for (usize index = 0; index < total; ++index) {
            listed = listed || backendAt(index).View() == entry.key.View();
        }

        if (!listed) {
            return fail(TargetProfileField::ShaderFormats, key);
        }

        ++key;
    }

    // backend마다 형식 목록(있음·비지 않음·상한·문법·전역 중복 — 전역 중복은 앞 backend까지 본다).
    for (usize index = 0; index < total; ++index) {
        const ShaderFormatList* list = profile.shaderFormats.Find(backendAt(index));
        if (list == nullptr || list->formats.IsEmpty() ||
            list->formats.Size() > CookedManifestMaxFormatsPerBackend) {
            return fail(TargetProfileField::ShaderFormats, index);
        }

        for (usize format = 0; format < list->formats.Size(); ++format) {
            const StringView id = list->formats[format].View();
            if (!IsValidShaderFormatId(id)) {
                return fail(TargetProfileField::ShaderFormats, index);
            }

            for (usize previous = 0; previous <= index; ++previous) {
                const ShaderFormatList* earlier = profile.shaderFormats.Find(backendAt(previous));
                const usize end = previous == index ? format : earlier->formats.Size();
                for (usize at = 0; at < end; ++at) {
                    if (earlier->formats[at].View() == id) {
                        return fail(TargetProfileField::ShaderFormats, index);
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

// backend 목록 하나를 매니페스트 표 뒤에 옮긴다(preview 표시).
Result<void> AppendManifestBackends(Allocator& allocator, const TargetProfile& profile,
                                    const Array<String>& names, bool preview,
                                    Array<CookedManifestBackend>& out) noexcept {
    for (const String& name : names) {
        const ShaderFormatList* list = profile.shaderFormats.Find(name);
        if (list == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // backend 수만큼 예약했다(빈 이름·형식 목록 추가는 할당하지 않는다).
        CookedManifestBackend& backend = *out.TryEmplaceBack(allocator).Value();
        backend.preview = preview;
        if (auto assigned = backend.name.TryAssign(name.View()); !assigned) {
            return assigned;
        }

        if (auto reserved = backend.formats.TryReserve(list->formats.Size()); !reserved) {
            return reserved;
        }

        for (const String& format : list->formats) {
            String& slot = *backend.formats.TryEmplaceBack(allocator).Value();
            if (auto assigned = slot.TryAssign(format.View()); !assigned) {
                return assigned;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MakeCookedManifestBackends(Allocator& allocator, const TargetProfile& profile,
                                        Array<CookedManifestBackend>& out) noexcept {
    out.Clear();
    const usize count = profile.graphicsBackends.Size() + profile.previewGraphicsBackends.Size();
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto shipped =
            AppendManifestBackends(allocator, profile, profile.graphicsBackends, false, out);
        !shipped) {
        return shipped;
    }

    return AppendManifestBackends(allocator, profile, profile.previewGraphicsBackends, true, out);
}

bool TargetProfileServesBackend(const TargetProfile& profile, StringView backend) noexcept {
    for (const String& name : profile.graphicsBackends) {
        if (name.View() == backend) {
            return true;
        }
    }

    for (const String& name : profile.previewGraphicsBackends) {
        if (name.View() == backend) {
            return true;
        }
    }

    return false;
}

Result<void> ApplyConfigJsonFile(Allocator& allocator, platform::FileSystem& files, StringView path,
                                 const AssignmentTarget& target, TextDiagnostics& diagnostics,
                                 ConfigJsonOutcome& outcome) noexcept {
    outcome = ConfigJsonOutcome{};
    Array<uint8> bytes(allocator);
    if (auto read = ReadWholeFile(files, path, ConfigJsonMaxFileBytes, bytes, outcome.existed);
        !read) {
        outcome.stage = ConfigJsonStage::File;
        return read;
    }

    if (!outcome.existed) {
        return Result<void>::Success();
    }

    // 사람이 고치는 설정 파일이라 JSON5로 읽는다(Docs/Design/ConfigSystem.ko.md 4.1절).
    JsonDocument document(allocator);
    JsonReadOptions read;
    read.syntax = JsonSyntax::Json5;
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), read);
    if (!parsed.Succeeded()) {
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        outcome.stage = ConfigJsonStage::Json;
        outcome.line = parsed.position.line;
        outcome.column = parsed.position.column;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 기본 옵션(Map 통째 교체)이다 — 키별 병합은 필드 플래그 TextMapMergeByKey가 고른다(10.3.1절).
    const TextCodecOptions options;
    auto prepared = reflection_text::ImportJson(document.Root(), target, options, diagnostics);
    if (!prepared) {
        if (prepared.Error() == ErrorCode::InvalidArgument) {
            outcome.stage = ConfigJsonStage::Text;
        }

        return Result<void>::Failure(prepared.Error());
    }

    auto published = prepared.Value().Publish();
    if (!published) {
        return Result<void>::Failure(published.Error());
    }

    return Result<void>::Success();
}

Result<void> ReadTargetProfile(const TargetProfileContext& context, StringView id,
                               TargetProfile& out, TextDiagnostics& diagnostics,
                               TargetProfileFailure* failure) noexcept {
    if (failure != nullptr) {
        *failure = TargetProfileFailure{};
    }

    if (!IsValidProfileId(id)) {
        return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::Id,
                           ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *context.allocator;
    out = TargetProfile(allocator);
    if (auto assigned = out.id.TryAssign(id); !assigned) {
        return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::None,
                           assigned.Error());
    }

    auto lease =
        context.types->AcquireValueType(GeneratedType<TargetProfile>::Id(), TypeKind::Struct);
    if (!lease) {
        return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::None,
                           lease.Error());
    }

    const AssignmentTarget target =
        AssignmentTarget::Value(*context.registry, context.access, lease.Value(), &out, allocator);
    struct Layer {
        StringView directory;
        TargetProfileFile file;
    };
    const Layer layers[] = {{context.engineConfigDirectory, TargetProfileFile::EngineProfile},
                            {context.projectConfigDirectory, TargetProfileFile::ProjectProfile}};
    String path(allocator);
    for (const Layer& layer : layers) {
        if (layer.file == TargetProfileFile::ProjectProfile && layer.directory.IsEmpty()) {
            continue;
        }

        path.Clear();
        const StringView pieces[] = {layer.directory,     "/", TargetProfileDirectory, "/", id,
                                     ProfileJsonExtension};
        for (StringView piece : pieces) {
            if (auto appended = path.TryAppend(piece); !appended) {
                return ProfileFail(failure, layer.file, TargetProfileField::None, appended.Error());
            }
        }

        ConfigJsonOutcome outcome;
        if (auto applied = ApplyConfigJsonFile(allocator, *context.files, path.View(), target,
                                               diagnostics, outcome);
            !applied) {
            const ErrorCode error = applied.Error();
            TargetProfileField field = TargetProfileField::None;
            if (outcome.stage == ConfigJsonStage::File && error == ErrorCode::CapacityExceeded) {
                field = TargetProfileField::File;
            } else if (outcome.stage == ConfigJsonStage::Json) {
                field = TargetProfileField::Json;
                if (failure != nullptr) {
                    failure->line = outcome.line;
                    failure->column = outcome.column;
                }
            } else if (outcome.stage == ConfigJsonStage::Text) {
                field = TargetProfileField::Text;
            }

            return ProfileFail(failure, layer.file, field, error);
        }

        if (!outcome.existed && layer.file == TargetProfileFile::EngineProfile) {
            // 엔진 플랫폼 목록이 기준이다 — 프로젝트만의 프로파일은 받지 않는다.
            return ProfileFail(failure, layer.file, TargetProfileField::None,
                               ErrorCode::InvalidArgument);
        }

        if (out.id.View() != id) {
            return ProfileFail(failure, layer.file, TargetProfileField::Id,
                               ErrorCode::InvalidArgument);
        }
    }

    if (!IsValidProfileBulkAlignment(out.bulkAlignment)) {
        return ProfileFail(failure, TargetProfileFile::None, TargetProfileField::BulkAlignment,
                           ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckLodGroups(out, failure); !checked) {
        return checked;
    }

    if (auto checked = CheckAudioCook(out, failure); !checked) {
        return checked;
    }

    if (auto checked = CheckLayeredBudget(out, failure); !checked) {
        return checked;
    }

    if (auto checked = CheckMeshDistanceFields(out, failure); !checked) {
        return checked;
    }

    if (auto checked = CheckMeshLodGroups(out, failure); !checked) {
        return checked;
    }

    return CheckShaderFields(out, failure);
}

Result<void> ListTargetProfileIds(platform::FileSystem& files, StringView engineConfigDirectory,
                                  Array<String>& out) noexcept {
    out.Clear();
    String directory(out.GetAllocator());
    auto joined = directory.TryAssign(engineConfigDirectory);
    if (joined) {
        joined = directory.TryAppend("/");
    }

    if (joined) {
        joined = directory.TryAppend(TargetProfileDirectory);
    }

    if (!joined) {
        return joined;
    }

    ProfileIds collected{.ids = &out};
    const platform::FileStatus listed = files.EnumerateDirectory(
        directory.View().Data(), directory.View().ByteCount(), &CollectProfileId, &collected);
    if (!collected.kept) {
        out.Clear();
        return Result<void>::Failure(collected.kept.Error());
    }

    if (!listed) {
        out.Clear();
        return Result<void>::Failure(FileErrorCode(listed));
    }

    // byte 순서다(프로파일은 몇 개뿐이라 삽입 정렬).
    for (usize index = 1; index < out.Size(); ++index) {
        for (usize at = index;
             at > 0 && StringView::CompareBytes(out[at].View(), out[at - 1].View()) < 0; --at) {
            String moved = Move(out[at]);
            out[at] = Move(out[at - 1]);
            out[at - 1] = Move(moved);
        }
    }

    return Result<void>::Success();
}

Result<void> ReadHostTargetProfile(const TargetProfileContext& context, StringView platform,
                                   TargetProfile& out, TextDiagnostics& diagnostics,
                                   TargetProfileFailure* failure) noexcept {
    const StringView name = platform.IsEmpty() ? HostPlatformName() : platform;
    return ReadTargetProfile(context, name, out, diagnostics, failure);
}

TextureLodGroup FindTextureLodGroup(const TargetProfile& profile, TextureGroup group) noexcept {
    const TextureLodGroup* found = profile.textureLodGroups.Find(group);
    return found != nullptr ? *found : TextureLodGroup{};
}

} // namespace rocks
