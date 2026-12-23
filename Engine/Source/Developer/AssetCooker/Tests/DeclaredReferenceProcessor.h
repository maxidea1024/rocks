#pragma once

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/CookProcessor.h>

// 파생 에셋을 선언하는 패키지의 쿠킹 처리기다(Docs/Design/AssetSystem 23.5절 — 쿠킹 시험과 에디터
// 소스 시험이 함께 쓴다).
namespace rocks::cook_test {

using namespace rocks::editor_set_test;

// 선언한 파생 에셋을 hardList로 참조하게 하고 기본 쿠킹을 하는 처리기다. 참조는 쿠킹 뒤 비운다.
class DeclaredReferenceProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xDE21, 1}, Guid{0xDE21, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        if (context.derivedAssets.IsEmpty() || drop) {
            return CookProcessor::Cook(context);
        }

        ObjectRegistry& registry = *context.registry;
        auto level = registry.FindChild(context.access, context.package, "");
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        for (AssetId derived : context.derivedAssets) {
            auto package = context.dependencies->Open(derived, context.failure);
            if (!package) {
                return Result<void>::Failure(package.Error());
            }

            auto target = registry.FindChild(context.access, package.Value(), "");
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            // 참조 목록은 소유 객체를 빌린 동안에만 바꿀 수 있다.
            if (!WithBorrow<TestAsset>(registry, level.Value(), [&](TestAsset& asset) noexcept {
                    return registry
                        .AddReference(context.access, level.Value(), asset.hardList, target.Value())
                        .IsOk();
                })) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        }

        Result<void> cooked = CookProcessor::Cook(context);
        const bool cleared =
            WithBorrow<TestAsset>(registry, level.Value(), [&](TestAsset& asset) noexcept {
                return registry.ClearReferences(context.access, level.Value(), asset.hardList)
                    .IsOk();
            });
        if (cooked && !cleared) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return cooked;
    }

    // 참이면 선언한 파생 에셋을 참조하지 않는다(계약 위반).
    bool drop = false;
};

} // namespace rocks::cook_test
