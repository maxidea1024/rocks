#include <ScriptLevelHooks/ScriptClassKeys.h>

#include <AssetNugget/NuggetKey.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptRuntime/ScriptModuleReferences.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/Opcode.h>

// 레벨 cookKey의 Sparks 클래스 입력(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D7).
namespace rocks {

namespace {

StringView ModulePath(const sparks::BytecodeModule& module) noexcept {
    return module.String(module.path);
}

// type 클래스를 정의한 모듈 번호다(없으면 program.ModuleCount()).
usize FindClassModule(const ScriptProgram& program, TypeId type) noexcept {
    for (usize index = 0; index < program.ModuleCount(); ++index) {
        for (const sparks::BytecodeClass& declared : program.Module(index).classes) {
            if (TypeId{declared.id.high, declared.id.low} == type) {
                return index;
            }
        }
    }

    return program.ModuleCount();
}

} // namespace

ScriptClassKeys::ScriptClassKeys(Allocator& allocator) noexcept
    : allocator_(allocator), starts_(allocator), imports_(allocator), uses_(allocator),
      others_(allocator) {
}

Result<void> ScriptClassKeys::Build(const ScriptProgram& program,
                                    const ScriptAssetLookup* lookup) noexcept {
    program_ = nullptr;
    starts_.Clear();
    imports_.Clear();
    others_.Clear();
    if (auto built = uses_.Build(program, lookup); !built) {
        return built;
    }

    const usize count = program.ModuleCount();
    for (usize index = 0; index < count; ++index) {
        if (auto pushed = starts_.TryPushBack(imports_.Size()); !pushed) {
            return pushed;
        }

        const sparks::BytecodeModule& module = program.Module(index);
        for (usize other = 0; other < count; ++other) {
            if (other != index &&
                ScriptModuleReferencesPath(module, ModulePath(program.Module(other)))) {
                if (auto pushed = imports_.TryPushBack(other); !pushed) {
                    return pushed;
                }
            }
        }
    }

    if (auto pushed = starts_.TryPushBack(imports_.Size()); !pushed) {
        return pushed;
    }

    program_ = &program;
    return Result<void>::Success();
}

Result<void> ScriptClassKeys::AddUses(const ScriptAssetUses& uses) noexcept {
    return others_.TryPushBack(&uses);
}

Result<void> ScriptClassKeys::AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept {
    if (auto appended = uses_.AppendClassAssets(type, out); !appended) {
        return appended;
    }

    for (const ScriptAssetUses* other : others_) {
        if (auto appended = other->AppendClassAssets(type, out); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<bool> ScriptClassKeys::WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept {
    if (program_ == nullptr) {
        return Result<bool>::Success(false);
    }

    const ScriptProgram& program = *program_;
    const usize defining = FindClassModule(program, type);
    if (defining == program.ModuleCount()) {
        return Result<bool>::Success(false);
    }

    // import 닫힘을 모은다(넓이 우선 — closure가 작업 목록이다).
    Array<bool> seen(allocator_);
    if (auto sized = seen.TryResize(program.ModuleCount()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    Array<usize> closure(allocator_);
    if (auto pushed = closure.TryPushBack(defining); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    seen[defining] = true;
    for (usize at = 0; at < closure.Size(); ++at) {
        const usize module = closure[at];
        for (usize edge = starts_[module]; edge < starts_[module + 1]; ++edge) {
            const usize imported = imports_[edge];
            if (seen[imported]) {
                continue;
            }

            seen[imported] = true;
            if (auto pushed = closure.TryPushBack(imported); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }
    }

    // 경로 순이다(모듈 수가 작아 삽입 정렬).
    for (usize at = 1; at < closure.Size(); ++at) {
        const usize moving = closure[at];
        const StringView path = ModulePath(program.Module(moving));
        usize slot = at;
        while (slot > 0 &&
               StringView::CompareBytes(path, ModulePath(program.Module(closure[slot - 1]))) < 0) {
            closure[slot] = closure[slot - 1];
            --slot;
        }

        closure[slot] = moving;
    }

    // 형식이 오르면 같은 원문도 등록이 달라질 수 있으므로 다시 굽는다.
    writer.WriteU32(sparks::BytecodeFormatVersion);
    writer.WriteU32(static_cast<uint32>(closure.Size()));
    for (const usize index : closure) {
        const sparks::BytecodeModule& module = program.Module(index);
        writer.WriteString(ModulePath(module));
        // 같은 원문도 컴파일러가 바뀌면 다른 코드가 되므로 만든 컴파일러의 버전도 넣는다.
        writer.WriteString(module.compiler != sparks::NoBytecodeIndex
                               ? module.String(module.compiler)
                               : StringView());
        writer.WriteBytes(Span<const uint8>(module.contentHash, sparks::BytecodeHashBytes));
        const Span<const ScriptAssetLiteral> literals = uses_.Literals(index);
        writer.WriteU32(static_cast<uint32>(literals.Size()));
        for (const ScriptAssetLiteral& literal : literals) {
            writer.WriteGuid(literal.asset.value);
        }
    }

    // 위 모듈 표는 첫 프로그램의 것이다. 클래스가 상주시키는 에셋은 모든 프로그램을 합친 것이므로
    // 그 목록을 따로 넣는다(프로그램을 더하거나 빼도 셀마다의 몫이 바뀐다).
    Array<AssetId> assets(allocator_);
    if (auto appended = AppendClassAssets(type, assets); !appended) {
        return Result<bool>::Failure(appended.Error());
    }

    algo::Sort(assets.View(), [](AssetId left, AssetId right) noexcept {
        return GuidLess(left.value, right.value);
    });
    for (usize at = 0; at < assets.Size(); ++at) {
        if (at == 0 || assets[at] != assets[at - 1]) {
            writer.WriteGuid(assets[at].value);
        }
    }

    writer.WriteGuid(Guid{});
    return Result<bool>::Success(true);
}

} // namespace rocks
