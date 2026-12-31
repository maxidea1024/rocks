#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>

// 임포트 서비스 시험이 함께 쓰는 가짜 문맥이다(Docs/Design/UnrealExchange 21.5, 23.5절).
namespace rocks::import_test {

// 가짜 임포트 문맥이다(출력은 미리 만든 에셋, OpenAsset은 id와 객체의 표, 경고 기록). 표는 문맥보다
// 오래 산다.
class FakeImportContext : public AssetImportContext {
public:
    struct Asset {
        AssetId id{};
        ObjectHandle object{};
    };

    FakeImportContext(ObjectRegistry& registry, Allocator& allocator, Span<const Asset> assets,
                      ObjectHandle output, bool reimport) noexcept
        : warnings(allocator), registry_(registry), access_(registry.OwnerAccess()),
          assets_(assets), output_(output), reimport_(reimport) {
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return {};
    }

    const void* Options() const noexcept override {
        return nullptr;
    }

    bool IsReimport() const noexcept override {
        return reimport_;
    }

    ObjectRegistry& Registry() noexcept override {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView, TypeId) noexcept override {
        return Result<ObjectHandle>::Success(output_);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle, Array<uint8>&&) noexcept override {
        return Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
    }

    // 서비스처럼 경고인 코드만 받는다.
    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        if (!AssetDiagnosticIsWarning(code)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return warnings.TryPushBack(Warning{code, detail});
    }

    // 서비스는 실패마다 Fail을 한 번 부른다(첫 진단을 남긴다).
    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        ++failCount;
        if (failCount == 1) {
            failCode = code;
            failDetail = detail;
        }

        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept override {
        ++opened;
        for (const Asset& known : assets_) {
            if (known.id == asset) {
                return Result<ObjectHandle>::Success(known.object);
            }
        }

        (void)Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> EditAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize GroupSize() const noexcept override {
        return 1;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize) const noexcept override {
        return {};
    }

    struct Warning {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        uint64 detail = 0;
    };

    Array<Warning> warnings;
    uint32 opened = 0;
    uint32 failCount = 0;
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 failDetail = 0;

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Span<const Asset> assets_;
    ObjectHandle output_;
    bool reimport_;
};

} // namespace rocks::import_test
