#include <ScriptLevelHooks/ScriptClassKeys.h>

#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <ScriptAssets/ScriptAssetLookup.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptRuntime/ScriptModuleReferences.h>
#include <SparksVm/Bytecode.h>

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

// 에셋 리터럴 참조인지다(id는 대상 에셋 타입 — 25장 29.16절 a3c2-D1. 태그·액션 등 다른 검증
// 리터럴은 0이다).
bool IsAssetLiteral(const sparks::BytecodeRef& ref) noexcept {
    return ref.kind == sparks::BytecodeRefKind::Literal && !ref.id.IsZero();
}

} // namespace

ScriptClassKeys::ScriptClassKeys(Allocator& allocator) noexcept
    : allocator_(allocator), starts_(allocator), imports_(allocator), literalStarts_(allocator),
      literals_(allocator) {
}

Result<void> ScriptClassKeys::Build(const ScriptProgram& program,
                                    const ScriptAssetLookup* lookup) noexcept {
    program_ = nullptr;
    starts_.Clear();
    imports_.Clear();
    literalStarts_.Clear();
    literals_.Clear();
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

        if (auto pushed = literalStarts_.TryPushBack(literals_.Size()); !pushed) {
            return pushed;
        }

        for (const sparks::BytecodeRef& ref : module.refs) {
            if (!IsAssetLiteral(ref)) {
                continue;
            }

            AssetId asset{};
            if (lookup != nullptr) {
                auto found = lookup->FindByPath(module.String(ref.detail));
                if (found) {
                    asset = found.Value();
                } else if (found.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(found.Error());
                }
            }

            if (auto pushed = literals_.TryPushBack(asset); !pushed) {
                return pushed;
            }
        }
    }

    if (auto pushed = starts_.TryPushBack(imports_.Size()); !pushed) {
        return pushed;
    }

    if (auto pushed = literalStarts_.TryPushBack(literals_.Size()); !pushed) {
        return pushed;
    }

    program_ = &program;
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

    writer.WriteU32(static_cast<uint32>(closure.Size()));
    for (const usize index : closure) {
        const sparks::BytecodeModule& module = program.Module(index);
        writer.WriteString(ModulePath(module));
        writer.WriteBytes(Span<const uint8>(module.contentHash, sparks::BytecodeHashBytes));
        const usize first = literalStarts_[index];
        const usize end = literalStarts_[index + 1];
        writer.WriteU32(static_cast<uint32>(end - first));
        for (usize literal = first; literal < end; ++literal) {
            writer.WriteGuid(literals_[literal].value);
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
