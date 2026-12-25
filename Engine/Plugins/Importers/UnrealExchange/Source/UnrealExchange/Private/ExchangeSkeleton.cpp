#include <UnrealExchange/ExchangeSkeleton.h>
#include <UnrealExchange/ExchangeSkeletonSettings.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

#include "ExchangeMeshCommon.h"

// 교환 스켈레톤 → 스켈레톤 임포트 명세 변환이다(Docs/Design/UnrealExchange 6.4절 1번).

namespace rocks {

namespace exchange_skeleton {

using namespace exchange_detail;
using SettingRow = ExchangeSkeletonSettingRow;

inline constexpr LogCategory LogUnrealExchangeSkeleton{"UnrealExchangeSkeleton"};

// 커브 메타데이터 AssetUserData 클래스다(커브는 data.curves에 있다 — 6.3절 2번).
constexpr StringView CurveMetaDataClass = "/Script/Engine.AnimCurveMetaData";
// 그래프의 레이어 노드가 쓰는 방식이라 옮기지 않는다(21.8절).
constexpr StringView BlendMaskMode = "BlendMask";
// UE EBlendProfileMode 이름이다(BoneBlendProfileMode 열거 순서).
constexpr StringView BlendProfileModeNames[] = {"TimeFactor", "WeightFactor"};
static_assert(sizeof(BlendProfileModeNames) / sizeof(BlendProfileModeNames[0]) ==
                  BoneBlendProfileModeCount,
              "blend profile mode names must list every BoneBlendProfileMode value in order");
// 커브 maxLod 상한(uint8)이다.
constexpr uint64 MaxCurveLod = NumericLimits<uint8>::Max();

} // namespace exchange_skeleton

// ExchangeSkeleton::Build의 단계들이다.
struct ExchangeSkeletonBuilder : exchange_detail::ExchangeMeshContext {
    ExchangeSkeleton& skeleton;
    const ExchangeSkeletonInput& input;

    Result<void> ReadCurves() noexcept {
        using namespace exchange_skeleton;
        const JsonValue curves = Member(input.asset->data, "curves");
        if (!OptArray(curves)) {
            return Corrupt(0);
        }

        for (usize index = 0; index < curves.Size(); ++index) {
            const JsonValue item = curves.At(index);
            const JsonValue linked = Member(item, "linkedBones");
            SkeletonImportCurve curve;
            uint64 maxLod = 0;
            if (!ReadString(Member(item, "name"), curve.name) ||
                !ReadBool(Member(item, "isMaterial"), curve.isMaterial) ||
                !ReadBool(Member(item, "isMorphTarget"), curve.isMorphTarget) ||
                !ReadUInt(Member(item, "maxLod"), maxLod) || maxLod > MaxCurveLod ||
                !linked.IsArray()) {
                return Corrupt(index);
            }

            curve.maxLod = static_cast<uint8>(maxLod);
            ExchangeSkeleton::NameRange range;
            range.start = skeleton.linkedBones_.Size();
            range.count = linked.Size();
            for (usize bone = 0; bone < linked.Size(); ++bone) {
                StringView name;
                if (!ReadString(linked.At(bone), name)) {
                    return Corrupt(index);
                }

                if (auto pushed = skeleton.linkedBones_.TryPushBack(name); !pushed) {
                    return pushed;
                }
            }

            if (auto pushed = skeleton.curves_.TryPushBack(curve); !pushed) {
                return pushed;
            }

            if (auto pushed = skeleton.curveBones_.TryPushBack(range); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadVirtualBones() noexcept {
        using namespace exchange_skeleton;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::VirtualBones);
        const JsonValue bones = Member(skeleton.translated_.Root(), "VirtualBones");
        if (!OptArray(bones)) {
            return Corrupt(Detail);
        }

        for (usize index = 0; index < bones.Size(); ++index) {
            const JsonValue item = bones.At(index);
            SkeletonImportVirtualBone bone;
            if (!ReadString(Member(item, "SourceBoneName"), bone.sourceBone) ||
                !ReadString(Member(item, "TargetBoneName"), bone.targetBone) ||
                !ReadString(Member(item, "VirtualBoneName"), bone.name)) {
                return Corrupt(Detail);
            }

            if (auto pushed = skeleton.virtualBones_.TryPushBack(bone); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadSlotGroups() noexcept {
        using namespace exchange_skeleton;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::SlotGroups);
        const JsonValue groups = Member(skeleton.translated_.Root(), "SlotGroups");
        if (!OptArray(groups)) {
            return Corrupt(Detail);
        }

        // UE는 이름이 None인 슬롯도 등록한다(21.2절). 그런 항목은 빼고 한 번 알린다.
        bool unnamed = false;
        for (usize index = 0; index < groups.Size(); ++index) {
            const JsonValue item = groups.At(index);
            const JsonValue slots = Member(item, "SlotNames");
            SkeletonImportSlotGroup group;
            if (!ReadString(Member(item, "GroupName"), group.name) || !slots.IsArray()) {
                return Corrupt(Detail);
            }

            const usize firstSlot = skeleton.slots_.Size();
            for (usize slot = 0; slot < slots.Size(); ++slot) {
                StringView name;
                if (!ReadString(slots.At(slot), name)) {
                    return Corrupt(Detail);
                }

                if (WithoutNone(name).IsEmpty()) {
                    unnamed = true;
                    continue;
                }

                if (auto pushed = skeleton.slots_.TryPushBack(name); !pushed) {
                    return pushed;
                }
            }

            if (WithoutNone(group.name).IsEmpty()) {
                unnamed = true;
                if (auto dropped = skeleton.slots_.TryResize(firstSlot); !dropped) {
                    return dropped;
                }

                continue;
            }

            ExchangeSkeleton::NameRange range;
            range.start = firstSlot;
            range.count = skeleton.slots_.Size() - firstSlot;
            if (auto pushed = skeleton.slotGroups_.TryPushBack(group); !pushed) {
                return pushed;
            }

            if (auto pushed = skeleton.groupSlots_.TryPushBack(range); !pushed) {
                return pushed;
            }
        }

        return unnamed ? Warn(AssetDiagnosticCode::UnsupportedSetting, Detail, "SlotGroups")
                       : Result<void>::Success();
    }

    // first부터의 scale 가운데 그 본의 것이다(UE FName처럼 대소문자를 가리지 않는다). 없으면
    // nullptr이다.
    SkeletonImportBlendScale* FindBlendScale(usize first, StringView boneName) noexcept {
        for (usize at = first; at < skeleton.blendScales_.Size(); ++at) {
            if (EqualsIgnoringAsciiCase(skeleton.blendScales_[at].boneName, boneName)) {
                return &skeleton.blendScales_[at];
            }
        }

        return nullptr;
    }

    // 프로필 하나의 본 목록을 blendScales_ 뒤에 더한다. 쓸 수 없는 항목은 UE가 보이는 결과에 맞추고
    // changed를 참으로 둔다(21.8절).
    Result<void> ReadBlendScales(JsonValue entries, bool& changed) noexcept {
        using namespace exchange_skeleton;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::BlendProfiles);
        const usize first = skeleton.blendScales_.Size();
        for (usize index = 0; index < entries.Size(); ++index) {
            const JsonValue item = entries.At(index);
            const JsonValue scale = Member(item, "BlendScale");
            SkeletonImportBlendScale entry;
            if (!ReadString(Member(Member(item, "BoneReference"), "BoneName"), entry.boneName) ||
                !scale.IsValid() || !OptFloat(scale, entry.scale)) {
                return Corrupt(Detail);
            }

            // 음의 무한대도 UE처럼 0이다.
            if (entry.scale < 0.0f) {
                changed = true;
                entry.scale = 0.0f;
            }

            if (WithoutNone(entry.boneName).IsEmpty() || !math::IsFinite(entry.scale)) {
                changed = true;
                continue;
            }

            // UE FillBoneScalesArray는 항목을 순서대로 써서 마지막 것이 남는다.
            if (SkeletonImportBlendScale* const earlier = FindBlendScale(first, entry.boneName)) {
                changed = true;
                earlier->scale = entry.scale;
                continue;
            }

            if (auto pushed = skeleton.blendScales_.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadBlendProfiles() noexcept {
        using namespace exchange_skeleton;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::BlendProfiles);
        const JsonValue profiles = Member(skeleton.translated_.Root(), "BlendProfiles");
        if (!OptArray(profiles)) {
            return Corrupt(Detail);
        }

        for (usize index = 0; index < profiles.Size(); ++index) {
            const JsonValue item = profiles.At(index);
            const JsonValue properties = Member(item, "properties");
            const JsonValue entries = Member(properties, "ProfileEntries");
            // UE 생성자의 기본값이다.
            StringView mode = "WeightFactor";
            SkeletonImportBlendProfile profile;
            if (!ReadString(Member(item, "subobject"), profile.name) || !properties.IsObject() ||
                !OptString(Member(properties, "Mode"), mode) || !OptArray(entries)) {
                return Corrupt(Detail);
            }

            if (mode == BlendMaskMode) {
                Log::Warning(LogUnrealExchangeSkeleton,
                             "Unreal skeleton {Path} has blend mask {Profile}; blend masks are not "
                             "imported",
                             input.asset->objectPath, profile.name);
                if (auto warned =
                        Warn(AssetDiagnosticCode::UnsupportedSetting, Detail, profile.name);
                    !warned) {
                    return warned;
                }

                continue;
            }

            const usize found = FindName(BlendProfileModeNames, mode);
            if (found == BoneBlendProfileModeCount) {
                return Corrupt(Detail);
            }

            profile.mode = static_cast<BoneBlendProfileMode>(found);
            ExchangeSkeleton::NameRange range;
            range.start = skeleton.blendScales_.Size();
            bool changed = false;
            if (auto read = ReadBlendScales(entries, changed); !read) {
                return read;
            }

            range.count = skeleton.blendScales_.Size() - range.start;
            if (auto pushed = skeleton.blendProfiles_.TryPushBack(profile); !pushed) {
                return pushed;
            }

            if (auto pushed = skeleton.profileScales_.TryPushBack(range); !pushed) {
                return pushed;
            }

            if (changed) {
                Log::Warning(
                    LogUnrealExchangeSkeleton,
                    "Blend profile {Profile} of Unreal skeleton {Path} has entries with no "
                    "bone, a repeated bone, or a negative or non-finite scale; they were "
                    "dropped or corrected",
                    profile.name, input.asset->objectPath);
                if (auto warned =
                        Warn(AssetDiagnosticCode::UnsupportedSetting, Detail, profile.name);
                    !warned) {
                    return warned;
                }
            }
        }

        return Result<void>::Success();
    }

    // 커브 메타데이터가 아닌 AssetUserData가 있으면 경고 하나다(6.4절 1번).
    Result<void> CheckAssetUserData() noexcept {
        using namespace exchange_skeleton;
        constexpr uint64 Detail = static_cast<uint64>(SettingRow::AssetUserData);
        const JsonValue items = Member(input.asset->settings, "AssetUserData");
        if (!OptArray(items)) {
            return Corrupt(Detail);
        }

        for (usize index = 0; index < items.Size(); ++index) {
            StringView type;
            const JsonValue item = items.At(index);
            if (!item.IsNull() &&
                (!ReadString(Member(item, "class"), type) || type != CurveMetaDataClass)) {
                return Warn(AssetDiagnosticCode::UnsupportedSetting, Detail, "AssetUserData");
            }
        }

        return Result<void>::Success();
    }

    void Finish() noexcept {
        for (usize index = 0; index < skeleton.curves_.Size(); ++index) {
            const ExchangeSkeleton::NameRange range = skeleton.curveBones_[index];
            skeleton.curves_[index].linkedBones =
                Span<const StringView>(skeleton.linkedBones_.Data() + range.start, range.count);
        }

        for (usize index = 0; index < skeleton.slotGroups_.Size(); ++index) {
            const ExchangeSkeleton::NameRange range = skeleton.groupSlots_[index];
            skeleton.slotGroups_[index].slots =
                Span<const StringView>(skeleton.slots_.Data() + range.start, range.count);
        }

        for (usize index = 0; index < skeleton.blendProfiles_.Size(); ++index) {
            const ExchangeSkeleton::NameRange range = skeleton.profileScales_[index];
            skeleton.blendProfiles_[index].bones = Span<const SkeletonImportBlendScale>(
                skeleton.blendScales_.Data() + range.start, range.count);
        }

        SkeletonImportSpec& spec = skeleton.spec_;
        spec.bones = skeleton.bones_.View();
        spec.retargetModes = skeleton.retargetModes_.View();
        spec.virtualBones = skeleton.virtualBones_.View();
        spec.sockets = skeleton.sockets_.View();
        spec.curves = skeleton.curves_.View();
        spec.slotGroups = skeleton.slotGroups_.View();
        spec.blendProfiles = skeleton.blendProfiles_.View();
        spec.replaceOnReimport = true;
    }
};

ExchangeSkeleton::ExchangeSkeleton(Allocator& allocator) noexcept
    : allocator_(&allocator), translated_(allocator), bones_(allocator), retargetModes_(allocator),
      virtualBones_(allocator), sockets_(allocator), curves_(allocator), curveBones_(allocator),
      linkedBones_(allocator), slotGroups_(allocator), groupSlots_(allocator), slots_(allocator),
      blendProfiles_(allocator), profileScales_(allocator), blendScales_(allocator),
      warnings_(allocator) {
}

Result<void> ExchangeSkeleton::Build(const ExchangeSkeletonInput& input,
                                     ExchangeMeshFailure& failure) noexcept {
    using namespace exchange_skeleton;
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        input.asset->exchangeClass != ExchangeClass::Skeleton || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    ExchangeSkeletonBuilder builder{{failure, *allocator_, *input.registry, input.access,
                                     input.references, *input.registry->Names(), warnings_},
                                    *this,
                                    input};
    if (auto done = builder.Translate(input.asset->settings, ExchangeSkeletonSettingRows(),
                                      ExchangeClass::Skeleton, translated_);
        !done) {
        return done;
    }

    if (auto done = builder.ReadBones(Member(input.asset->data, "bones"), bones_, &retargetModes_);
        !done) {
        return done;
    }

    if (auto done = builder.ReadCurves(); !done) {
        return done;
    }

    if (auto done = builder.ReadVirtualBones(); !done) {
        return done;
    }

    if (auto done = builder.ReadBoneSockets(Member(translated_.Root(), "Sockets"), sockets_,
                                            static_cast<uint64>(SettingRow::Sockets));
        !done) {
        return done;
    }

    if (auto done = builder.ReadSlotGroups(); !done) {
        return done;
    }

    if (auto done = builder.ReadBlendProfiles(); !done) {
        return done;
    }

    if (auto done = builder.CheckAssetUserData(); !done) {
        return done;
    }

    builder.Finish();
    return Result<void>::Success();
}

} // namespace rocks
