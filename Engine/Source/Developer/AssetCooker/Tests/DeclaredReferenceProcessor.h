#pragma once

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/CookProcessor.h>

// 파생 에셋을 선언하는 패키지의 쿠킹 처리기다(Docs/Design/AssetSystem 24.5절 — 쿠킹 시험과 에디터
// 소스 시험이 함께 쓴다).
namespace rocks::cook_test {

using namespace rocks::editor_set_test;

// 선언한 파생 에셋을 hardList로(softOnly면 마지막 하나를 soft로) 참조하게 하고 기본 쿠킹을 하는
// 처리기다. 참조는 쿠킹 뒤 비운다.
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
            auto package = context.dependencies->OpenForReference(derived, context.failure);
            if (!package) {
                return Result<void>::Failure(package.Error());
            }

            auto target = registry.FindChild(context.access, package.Value(), "");
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            if (softOnly) {
                if (!AssignSoft(registry, level.Value(), derived)) {
                    return Result<void>::Failure(ErrorCode::TypeMismatch);
                }

                continue;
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
        if (cooked && !(cleared && AssignSoft(registry, level.Value(), AssetId{}))) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return cooked;
    }

    // 참이면 선언한 파생 에셋을 참조하지 않는다(계약 위반).
    bool drop = false;
    // 참이면 Soft로만 참조한다(셀이 자기 것을 적는 레벨과 같다).
    bool softOnly = false;

private:
    static bool AssignSoft(ObjectRegistry& registry, ObjectHandle asset, AssetId value) noexcept {
        return WithBorrow<TestAsset>(registry, asset, [&](TestAsset& target) noexcept {
            return target.soft.TryAssign(value, StringView()).IsOk();
        });
    }
};

} // namespace rocks::cook_test
