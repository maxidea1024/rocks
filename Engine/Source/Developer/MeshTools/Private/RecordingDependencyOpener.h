#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::mesh_cook {

// 다른 CookDependencyOpener를 부르면서, 찾거나 연 에셋을 적는다. 열기 전에 적으므로 열지 못한 것도
// 남는다. assets에 이미 있는 것은 더하지 않는다.
class RecordingDependencyOpener final : public CookDependencyOpener {
public:
    // inner와 assets는 이 객체보다 오래 살아야 한다.
    RecordingDependencyOpener(CookDependencyOpener& inner, Array<AssetId>& assets) noexcept
        : inner_(inner), assets_(assets) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        Record(id);
        return inner_.Open(id, failure);
    }

    Result<ObjectHandle> OpenForReference(AssetId id, AssetDiagnostic* failure) noexcept override {
        Record(id);
        return inner_.OpenForReference(id, failure);
    }

    PackageBulkSource* BulkSource(AssetId id) noexcept override {
        Record(id);
        return inner_.BulkSource(id);
    }

    Result<ObjectHandle> Substitute(ObjectHandle asset) noexcept override {
        return inner_.Substitute(asset);
    }

    // 적다가 난 오류(할당 실패)다. None이면 빠짐없이 적었다.
    ErrorCode RecordError() const noexcept {
        return error_;
    }

private:
    void Record(AssetId id) noexcept {
        for (const AssetId& asset : assets_) {
            if (asset == id) {
                return;
            }
        }

        if (auto pushed = assets_.TryPushBack(id); !pushed) {
            error_ = pushed.Error();
        }
    }

    CookDependencyOpener& inner_;
    Array<AssetId>& assets_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::mesh_cook
