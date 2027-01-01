#include "BakeTextureInput.h"

#include "../Bulk/BakeBulkReader.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::bake_texture {

namespace bake_texture_input_file {

namespace {

using bake_bulk::BakeBulk;

// 쓰는 쿠킹 mip 수다.
uint32 UsedMips(const BakeTextureSource& source, const BakeTextureOptions& options) noexcept {
    return options.firstMipOnly ? 1 : source.mips;
}

// 쿠킹 mip의 byte가 든 bulk다. 스트리밍 mip은 제 bulk, 꼬리 mip은 꼬리 bulk다.
const BulkDataRef& BulkOf(const TexturePlatformData& data, const TextureMipData& mip) noexcept {
    return mip.bulk.IsEmpty() ? data.tailBulk : mip.bulk;
}

const BakeBulk* FindBulk(Span<const BakeBulk> bulks, AssetId package,
                         const BulkDataRef& ref) noexcept {
    for (const BakeBulk& bulk : bulks) {
        if (bulk.package == package && bulk.ref == ref) {
            return &bulk;
        }
    }

    return nullptr;
}

// 이미 찾은 것은 다시 찾지 않는다(꼬리 mip들은 bulk 하나를 나눠 쓴다).
Result<void> Locate(EditorPackageSet& packages, AssetId package, const BulkDataRef& ref,
                    Array<BakeBulk>& out) noexcept {
    if (FindBulk(out.View(), package, ref) != nullptr) {
        return Result<void>::Success();
    }

    BakeBulk bulk(out.GetAllocator());
    bulk.package = package;
    bulk.ref = ref;
    if (auto opened = packages.Open(package); !opened) {
        if (opened.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(opened.Error());
        }

        bulk.error = opened.Error();
    } else if (auto located = bake_bulk::LocateBakeBulk(packages, bulk); !located) {
        return located;
    }

    return out.TryPushBack(Move(bulk));
}

// bulk 하나를 통째로 읽는다. 못 읽은 까닭은 failure에 남긴다.
Result<void> ReadBulk(bake_bulk::BakeBulkReader& reader, const BakeBulk* bulk, Array<uint8>& out,
                      BakeTextureFailure& failure, AssetDiagnosticCode cause) noexcept {
    auto read =
        bulk != nullptr ? reader.Read(*bulk, out) : Result<void>::Failure(ErrorCode::NotFound);
    if (read || read.Error() == ErrorCode::Cancelled) {
        return read;
    }

    return failure.Report(read.Error(), cause);
}

// 쓰는 mip마다 bulk에서 제 구간을 떼어 잇는다(padding은 넣지 않는다).
Result<void> ReadCooked(bake_bulk::BakeBulkReader& reader, const BakeTextureSource& source,
                        const BakeTextureOptions& options, Span<const BakeBulk> bulks,
                        BakeTextureInput& out, BakeTextureFailure& failure) noexcept {
    Array<uint8> bytes(out.bytes.GetAllocator());
    const BakeBulk* loaded = nullptr;
    const uint32 mips = UsedMips(source, options);
    for (uint32 index = 0; index < mips; ++index) {
        const TextureMipData& mip = source.platform.mips[index];
        const BakeBulk* bulk = FindBulk(bulks, source.package, BulkOf(source.platform, mip));
        if (bulk == nullptr || bulk != loaded) {
            if (auto read = ReadBulk(reader, bulk, bytes, failure, AssetDiagnosticCode::None);
                !read || failure.failed) {
                return read;
            }

            loaded = bulk;
        }

        const usize offset = mip.bulk.IsEmpty() ? static_cast<usize>(mip.tailOffset) : 0;
        auto slice = bytes.View().TrySlice(offset, static_cast<usize>(mip.byteSize));
        if (!slice) {
            return failure.Report(slice.Error());
        }

        if (auto copied = out.bytes.TryAppend(slice.Value()); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace bake_texture_input_file

Result<void> LocateBakeTexture(EditorPackageSet& packages, const BakeTextureSource& source,
                               const BakeTextureOptions& options,
                               Array<bake_bulk::BakeBulk>& out) noexcept {
    using namespace bake_texture_input_file;
    out.Clear();
    if (source.cooked) {
        const uint32 mips = UsedMips(source, options);
        for (uint32 index = 0; index < mips; ++index) {
            if (auto located = Locate(packages, source.package,
                                      BulkOf(source.platform, source.platform.mips[index]), out);
                !located) {
                return located;
            }
        }

        return Result<void>::Success();
    }

    if (source.composite) {
        if (auto located = Locate(packages, source.compositePackage, source.compositeBulk, out);
            !located) {
            return located;
        }
    }

    return Locate(packages, source.package, source.sourceBulk, out);
}

Result<void> ReadBakeTextureInput(bake_bulk::BakeBulkReader& reader,
                                  const BakeTextureSource& source,
                                  const BakeTextureOptions& options,
                                  Span<const bake_bulk::BakeBulk> bulks, BakeTextureInput& out,
                                  BakeTextureFailure& failure) noexcept {
    using namespace bake_texture_input_file;
    out.bytes.Clear();
    out.compositeBytes.Clear();
    if (source.cooked) {
        return ReadCooked(reader, source, options, bulks, out, failure);
    }

    if (source.composite) {
        const BakeBulk* bulk = FindBulk(bulks, source.compositePackage, source.compositeBulk);
        if (auto read = ReadBulk(reader, bulk, out.compositeBytes, failure,
                                 AssetDiagnosticCode::InvalidSource);
            !read || failure.failed) {
            return read;
        }
    }

    return ReadBulk(reader, FindBulk(bulks, source.package, source.sourceBulk), out.bytes, failure,
                    AssetDiagnosticCode::InvalidSource);
}

} // namespace rocks::bake_texture
