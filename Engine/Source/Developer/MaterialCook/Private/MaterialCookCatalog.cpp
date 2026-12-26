#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialNodeLibrary.h>

// 쿠킹의 머티리얼 노드 카탈로그다(Docs/Design/MaterialSystem 12.8절 MS3c).
namespace rocks {

MaterialCookCatalog::MaterialCookCatalog(
    Allocator& allocator, NamePool& names,
    SharedPtr<const material::MaterialNodeSnapshot> nodes) noexcept
    : nodes_(Move(nodes)), names_(&names), registry_(allocator, names), catalog_(allocator),
      materialSchema_(material::MaterialGraphKind::Material, catalog_, names, allocator),
      functionSchema_(material::MaterialGraphKind::Function, catalog_, names, allocator) {
}

Result<void> MaterialCookCatalog::Initialize() noexcept {
    if (!materialSchema_.Ready() || !functionSchema_.Ready()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!nodes_) {
        auto current = material::MaterialNodeLibrary::Get().Current();
        if (!current) {
            return Result<void>::Failure(current.Error());
        }

        nodes_ = Move(current.Value());
    }

    if (auto opened = registry_.Initialize(); !opened) {
        return opened;
    }

    if (auto registered = registry_.RegisterSchema(materialSchema_, ModuleLease()); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    if (auto registered = registry_.RegisterSchema(functionSchema_, ModuleLease()); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    // 함수 그래프 전용 노드(FunctionInput·FunctionOutput)도 함수 도메인에 든다.
    const material::MaterialGraphSchema* const schemas[] = {&materialSchema_, &functionSchema_};
    for (const material::MaterialGraphSchema* schema : schemas) {
        for (const material::MaterialNodeGroup& group : nodes_->Groups()) {
            auto registered =
                catalog_.RegisterGroups(registry_, *schema, group.definitions, group.lease);
            if (!registered) {
                return Result<void>::Failure(registered.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
