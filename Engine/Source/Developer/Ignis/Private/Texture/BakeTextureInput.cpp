#include "BakeTextureInput.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Object/ObjectRegistry.h>

namespace rocks::bake_texture {

namespace bake_texture_input_file {

namespace {

// 쿠킹 mip 하나의 byte다(스트리밍 mip은 그 bulk의 앞 byteSize, 꼬리 mip은 꼬리 bulk 구간 — padding
// 제외).
Result<Span<const uint8>> PlatformMipBytes(const Package& package, const TexturePlatformData& data,
                                           const TextureMipData& mip) noexcept {
    if (!mip.bulk.IsEmpty()) {
        auto bulk = package.BulkBytes(mip.bulk);
        if (!bulk) {
            return bulk;
        }

        return bulk.Value().TrySlice(0, static_cast<usize>(mip.byteSize));
    }

    if (data.tailBulk.IsEmpty()) {
        return Result<Span<const uint8>>::Failure(ErrorCode::CorruptData);
    }

    auto tail = package.BulkBytes(data.tailBulk);
    if (!tail) {
        return tail;
    }

    return tail.Value().TrySlice(static_cast<usize>(mip.tailOffset),
                                 static_cast<usize>(mip.byteSize));
}

// 패키지 하나에서 bulk를 통째로 복사한다.
Result<void> CopyBulk(EditorPackageSet& packages, ObjectHandle package, const BulkDataRef& bulk,
                      Array<uint8>& out, BakeTextureFailure& failure) noexcept {
    auto resolved = packages.Registry().Resolve<Package>(packages.Access(), package);
    if (!resolved) {
        return failure.Report(resolved.Error(), AssetDiagnosticCode::MissingDependency);
    }

    auto value = resolved.Value().Get();
    if (!value) {
        return failure.Report(value.Error(), AssetDiagnosticCode::MissingDependency);
    }

    auto read = value.Value()->BulkBytes(bulk);
    if (!read) {
        return failure.Report(read.Error(), AssetDiagnosticCode::InvalidSource);
    }

    return out.TryAppend(read.Value());
}

Result<void> CopyCooked(EditorPackageSet& packages, const BakeTextureSource& source,
                        const BakeTextureOptions& options, BakeTextureInput& out,
                        BakeTextureFailure& failure) noexcept {
    auto resolved = packages.Registry().Resolve<Package>(packages.Access(), source.package);
    if (!resolved) {
        return failure.Report(resolved.Error());
    }

    auto value = resolved.Value().Get();
    if (!value) {
        return failure.Report(value.Error());
    }

    const uint32 mips = options.firstMipOnly ? 1 : source.mips;
    for (uint32 index = 0; index < mips; ++index) {
        auto read = PlatformMipBytes(*value.Value(), source.platform, source.platform.mips[index]);
        if (!read) {
            return failure.Report(read.Error());
        }

        if (auto copied = out.bytes.TryAppend(read.Value()); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace bake_texture_input_file

Result<void> ReadBakeTextureInput(EditorPackageSet& packages, const BakeTextureSource& source,
                                  const BakeTextureOptions& options, BakeTextureInput& out,
                                  BakeTextureFailure& failure) noexcept {
    using namespace bake_texture_input_file;
    out.bytes.Clear();
    out.compositeBytes.Clear();
    if (source.cooked) {
        return CopyCooked(packages, source, options, out, failure);
    }

    if (source.composite) {
        if (auto copied = CopyBulk(packages, source.compositePackage, source.compositeBulk,
                                   out.compositeBytes, failure);
            !copied || failure.failed) {
            return copied;
        }
    }

    return CopyBulk(packages, source.package, source.sourceBulk, out.bytes, failure);
}

} // namespace rocks::bake_texture
