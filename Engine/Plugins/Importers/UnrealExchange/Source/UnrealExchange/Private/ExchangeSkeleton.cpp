#include <UnrealExchange/ExchangeSkeleton.h>
#include <UnrealExchange/ExchangeSkeletonSettings.h>

#include "ExchangeMeshCommon.h"

// 교환 스켈레톤 → 스켈레톤 임포트 명세 변환이다(Docs/Design/UnrealExchange 6.4절 1번).

namespace rocks {

namespace exchange_skeleton {

using namespace exchange_detail;
using SettingRow = ExchangeSkeletonSettingRow;

} // namespace exchange_skeleton

// ExchangeSkeleton::Build의 단계들이다.
struct ExchangeSkeletonBuilder : exchange_detail::ExchangeMeshContext {
    ExchangeSkeleton& skeleton;
    const ExchangeSkeletonInput& input;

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

    void Finish() noexcept {
        SkeletonImportSpec& spec = skeleton.spec_;
        spec.bones = skeleton.bones_.View();
        spec.retargetModes = skeleton.retargetModes_.View();
        spec.virtualBones = skeleton.virtualBones_.View();
        spec.sockets = skeleton.sockets_.View();
        spec.curves = skeleton.curves_.Link();
        spec.replaceOnReimport = true;
    }
};

ExchangeSkeleton::ExchangeSkeleton(Allocator& allocator) noexcept
    : allocator_(&allocator), translated_(allocator), bones_(allocator), retargetModes_(allocator),
      virtualBones_(allocator), sockets_(allocator), curves_(allocator), warnings_(allocator) {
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

    if (auto done = builder.ReadCurves(Member(input.asset->data, "curves"), curves_); !done) {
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

    if (auto done = builder.CheckAssetUserData(input.asset->settings, "AssetUserData", true,
                                               static_cast<uint64>(SettingRow::AssetUserData));
        !done) {
        return done;
    }

    if (auto done =
            builder.CheckAssetUserData(input.asset->settings, "AssetUserDataEditorOnly", true,
                                       static_cast<uint64>(SettingRow::AssetUserDataEditorOnly));
        !done) {
        return done;
    }

    builder.Finish();
    return Result<void>::Success();
}

} // namespace rocks
