#include <ScriptGame/ScriptAssetUses.h>

#include <Core/Error.h>
#include <ScriptAssets/ScriptAssetLookup.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/Opcode.h>

// 클래스가 함수에서 쓰는 하드 에셋을 모은다(Docs/Design/SparksRelease.ko.md 4.1절).
namespace rocks {

namespace {

StringView AssetUsesModulePath(const sparks::BytecodeModule& module) noexcept {
    return module.path == sparks::NoBytecodeIndex ? StringView() : module.String(module.path);
}

// text에서 처음 나오는 letter의 자리다(없으면 text의 길이).
usize AssetUsesFind(StringView text, char letter) noexcept {
    for (usize at = 0; at < text.ByteCount(); ++at) {
        if (text.Data()[at] == letter) {
            return at;
        }
    }

    return text.ByteCount();
}

// `<Class>.<이름>` 함수를 선언한 클래스의 번호다(최상위 함수·struct 메서드는 NoBytecodeIndex).
uint32 AssetUsesOwner(const sparks::BytecodeModule& module, StringView function) noexcept {
    const usize dot = AssetUsesFind(function, '.');
    if (dot == function.ByteCount()) {
        return sparks::NoBytecodeIndex;
    }

    const StringView owner(function.Data(), dot);
    for (uint32 index = 0; index < module.classes.Size(); ++index) {
        if (module.String(module.classes[index].name) == owner) {
            return index;
        }
    }

    return sparks::NoBytecodeIndex;
}

} // namespace

ScriptAssetUses::ScriptAssetUses(Allocator& allocator) noexcept
    : allocator_(allocator), literalStarts_(allocator), literals_(allocator),
      functionStarts_(allocator), owners_(allocator), classStarts_(allocator),
      madeStarts_(allocator), made_(allocator), callStarts_(allocator), calls_(allocator),
      useStarts_(allocator), uses_(allocator) {
}

Result<void> ScriptAssetUses::Build(const ScriptProgram& program,
                                    const ScriptAssetLookup* lookup) noexcept {
    program_ = nullptr;
    literalStarts_.Clear();
    literals_.Clear();
    functionStarts_.Clear();
    owners_.Clear();
    classStarts_.Clear();
    madeStarts_.Clear();
    made_.Clear();
    callStarts_.Clear();
    calls_.Clear();
    useStarts_.Clear();
    uses_.Clear();
    program_ = &program;
    auto fail = [this](const Result<void>& failure) noexcept {
        program_ = nullptr;
        return Result<void>::Failure(failure.Error());
    };

    // 함수 번호와 주인을 먼저 다 정한다(다른 모듈 함수를 가리키는 호출이 앞뒤로 온다).
    uint32 functions = 0;
    uint32 classes = 0;
    for (usize index = 0; index < program.ModuleCount(); ++index) {
        if (auto built = BuildModule(index, lookup); !built) {
            return fail(built);
        }

        if (auto pushed = functionStarts_.TryPushBack(functions); !pushed) {
            return fail(pushed);
        }

        if (auto pushed = classStarts_.TryPushBack(classes); !pushed) {
            return fail(pushed);
        }

        functions += static_cast<uint32>(program.Module(index).functions.Size());
        classes += static_cast<uint32>(program.Module(index).classes.Size());
    }

    if (auto pushed = literalStarts_.TryPushBack(literals_.Size()); !pushed) {
        return fail(pushed);
    }

    if (auto pushed = classStarts_.TryPushBack(classes); !pushed) {
        return fail(pushed);
    }

    Array<uint32> callees(allocator_);
    for (usize index = 0; index < program.ModuleCount(); ++index) {
        if (auto resolved = ResolveCallees(index, callees); !resolved) {
            return fail(resolved);
        }

        const uint32 count = static_cast<uint32>(program.Module(index).functions.Size());
        for (uint32 function = 0; function < count; ++function) {
            if (auto read = ReadFunction(index, function, callees.View()); !read) {
                return fail(read);
            }
        }
    }

    if (auto pushed = callStarts_.TryPushBack(static_cast<uint32>(calls_.Size())); !pushed) {
        return fail(pushed);
    }

    if (auto pushed = useStarts_.TryPushBack(static_cast<uint32>(uses_.Size())); !pushed) {
        return fail(pushed);
    }

    if (auto pushed = madeStarts_.TryPushBack(static_cast<uint32>(made_.Size())); !pushed) {
        return fail(pushed);
    }

    return Result<void>::Success();
}

Result<void> ScriptAssetUses::BuildModule(usize module, const ScriptAssetLookup* lookup) noexcept {
    const sparks::BytecodeModule& code = program_->Module(module);
    if (auto pushed = literalStarts_.TryPushBack(literals_.Size()); !pushed) {
        return pushed;
    }

    for (uint32 index = 0; index < code.refs.Size(); ++index) {
        // 에셋 리터럴의 id는 대상 에셋 타입이다(25장 29.16절 a3c2-D1). 태그·액션 등 다른 검증
        // 리터럴은 0이다.
        const sparks::BytecodeRef& ref = code.refs[index];
        if (ref.kind != sparks::BytecodeRefKind::Literal || ref.id.IsZero()) {
            continue;
        }

        ScriptAssetLiteral literal;
        literal.ref = index;
        literal.hard = IsHardAssetLiteral(code.String(ref.name), TypeId{ref.id.high, ref.id.low});
        if (lookup != nullptr) {
            auto found = lookup->FindByPath(code.String(ref.detail));
            if (found) {
                literal.asset = found.Value();
            } else if (found.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(found.Error());
            }
        }

        if (auto pushed = literals_.TryPushBack(literal); !pushed) {
            return pushed;
        }
    }

    for (const sparks::BytecodeFunction& function : code.functions) {
        if (auto pushed = owners_.TryPushBack(AssetUsesOwner(code, code.String(function.name)));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptAssetUses::ResolveCallees(usize module, Array<uint32>& callees) const noexcept {
    callees.Clear();
    const sparks::BytecodeModule& code = program_->Module(module);
    if (auto reserved = callees.TryReserve(code.refs.Size()); !reserved) {
        return reserved;
    }

    for (const sparks::BytecodeRef& ref : code.refs) {
        uint32 callee = NoFunction;
        if (ref.kind == sparks::BytecodeRefKind::Function) {
            callee = functionStarts_[module] + ref.detail;
        } else if (ref.kind == sparks::BytecodeRefKind::ImportedFunction) {
            callee = FindImported(code.String(ref.name));
        }

        // 자리는 위에서 잡았다.
        (void)callees.TryPushBack(callee);
    }

    return Result<void>::Success();
}

Result<void> ScriptAssetUses::ReadFunction(usize module, uint32 function,
                                           Span<const uint32> callees) noexcept {
    if (auto pushed = callStarts_.TryPushBack(static_cast<uint32>(calls_.Size())); !pushed) {
        return pushed;
    }

    if (auto pushed = useStarts_.TryPushBack(static_cast<uint32>(uses_.Size())); !pushed) {
        return pushed;
    }

    if (auto pushed = madeStarts_.TryPushBack(static_cast<uint32>(made_.Size())); !pushed) {
        return pushed;
    }

    // 읽은 모듈은 verifier를 지났으므로 참조 번호와 EXTRA 자리가 옳다.
    const sparks::BytecodeModule& code = program_->Module(module);
    const sparks::BytecodeFunction& body = code.functions[function];
    for (uint32 at = body.firstWord; at < body.firstWord + body.wordCount; ++at) {
        const uint32 word = code.words[at];
        const sparks::Opcode op = sparks::DecodeOpcode(word);
        if (op == sparks::Opcode::NewLit) {
            // EXTRA의 아래 16비트가 리터럴 참조다(위는 인자 수와 결과 bank).
            const uint32 ref = sparks::DecodeAx(code.words[at + 1]) & sparks::MaxBx;
            for (usize index = literalStarts_[module]; index < literalStarts_[module + 1];
                 ++index) {
                if (literals_[index].ref != ref || !literals_[index].hard) {
                    continue;
                }

                if (auto pushed = uses_.TryPushBack(static_cast<uint32>(index)); !pushed) {
                    return pushed;
                }
            }
        } else if (op == sparks::Opcode::NewC) {
            // 엔진 Component면 프로그램에 없다.
            ClassPlace place;
            if (FindClassByName(module, code.String(code.refs[sparks::DecodeBx(word)].name),
                                place)) {
                if (auto pushed = made_.TryPushBack(place); !pushed) {
                    return pushed;
                }
            }
        } else if (op == sparks::Opcode::Call || op == sparks::Opcode::CallW ||
                   op == sparks::Opcode::CallD) {
            const uint32 callee = callees[sparks::DecodeBx(word)];
            if (callee != NoFunction) {
                if (auto pushed = calls_.TryPushBack(callee); !pushed) {
                    return pushed;
                }
            }
        }

        at += sparks::InfoOf(op).extra ? 1 : 0;
    }

    return Result<void>::Success();
}

usize ScriptAssetUses::FindModule(StringView path) const noexcept {
    const usize count = program_->ModuleCount();
    for (usize index = 0; index < count; ++index) {
        if (AssetUsesModulePath(program_->Module(index)) == path) {
            return index;
        }
    }

    return count;
}

uint32 ScriptAssetUses::FindImported(StringView name) const noexcept {
    // 이름은 `<import 경로>:Owner.Name`이다(VM 링크와 같은 규칙 — 첫 `:`가 경로의 끝).
    const usize colon = AssetUsesFind(name, ':');
    if (colon == name.ByteCount()) {
        return NoFunction;
    }

    const usize module = FindModule(StringView(name.Data(), colon));
    if (module == program_->ModuleCount()) {
        return NoFunction;
    }

    const StringView member(name.Data() + colon + 1, name.ByteCount() - colon - 1);
    const sparks::BytecodeModule& code = program_->Module(module);
    for (uint32 index = 0; index < code.functions.Size(); ++index) {
        if (code.String(code.functions[index].name) == member) {
            return functionStarts_[module] + index;
        }
    }

    return NoFunction;
}

bool ScriptAssetUses::FindClass(TypeId type, ClassPlace& out) const noexcept {
    for (usize module = 0; module < program_->ModuleCount(); ++module) {
        const sparks::BytecodeModule& code = program_->Module(module);
        for (uint32 index = 0; index < code.classes.Size(); ++index) {
            const sparks::BytecodeStableId& id = code.classes[index].id;
            if (!id.IsZero() && TypeId{id.high, id.low} == type) {
                out = ClassPlace{module, index};
                return true;
            }
        }
    }

    return false;
}

bool ScriptAssetUses::FindBase(const ClassPlace& place, ClassPlace& out) const noexcept {
    const sparks::BytecodeModule& code = program_->Module(place.module);
    const sparks::BytecodeClass& declared = code.classes[place.index];
    if (declared.baseClass != sparks::NoBytecodeIndex) {
        out = ClassPlace{place.module, declared.baseClass};
        return true;
    }

    if (declared.baseName == sparks::NoBytecodeIndex) {
        return false;
    }

    // 다른 모듈의 Sparks 기반은 `<경로>:Class`이고, 엔진 기반은 `:`가 없다.
    const StringView name = code.String(declared.baseName);
    return AssetUsesFind(name, ':') != name.ByteCount() && FindClassByName(place.module, name, out);
}

bool ScriptAssetUses::FindClassByName(usize module, StringView name,
                                      ClassPlace& out) const noexcept {
    const usize colon = AssetUsesFind(name, ':');
    StringView member = name;
    if (colon != name.ByteCount()) {
        module = FindModule({name.Data(), colon});
        member = StringView(name.Data() + colon + 1, name.ByteCount() - colon - 1);
        if (module == program_->ModuleCount()) {
            return false;
        }
    }

    const sparks::BytecodeModule& code = program_->Module(module);
    for (uint32 index = 0; index < code.classes.Size(); ++index) {
        if (code.String(code.classes[index].name) == member) {
            out = ClassPlace{module, index};
            return true;
        }
    }

    return false;
}

Span<const ScriptAssetLiteral> ScriptAssetUses::Literals(usize module) const noexcept {
    const usize first = literalStarts_[module];
    return Span<const ScriptAssetLiteral>(literals_.Data() + first,
                                          literalStarts_[module + 1] - first);
}

Result<void> ScriptAssetUses::AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept {
    ClassPlace place;
    if (program_ == nullptr || uses_.IsEmpty() || !FindClass(type, place)) {
        return Result<void>::Success();
    }

    return AppendPlaceAssets(place, out);
}

Result<void> ScriptAssetUses::AppendServiceAssets(Array<AssetId>& out) const noexcept {
    if (program_ == nullptr || uses_.IsEmpty()) {
        return Result<void>::Success();
    }

    for (usize module = 0; module < program_->ModuleCount(); ++module) {
        const sparks::BytecodeModule& code = program_->Module(module);
        for (uint32 index = 0; index < code.classes.Size(); ++index) {
            if ((code.classes[index].flags & sparks::BytecodeClassService) == 0) {
                continue;
            }

            if (auto appended = AppendPlaceAssets(ClassPlace{module, index}, out); !appended) {
                return appended;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptAssetUses::RootClass(ClassPlace place, Array<bool>& rooted, Array<bool>& seen,
                                        Array<uint32>& work) const noexcept {
    // 이미 본 클래스에서 멈춘다(손상된 프로그램의 순환도).
    while (!rooted[classStarts_[place.module] + place.index]) {
        rooted[classStarts_[place.module] + place.index] = true;
        const uint32 first = functionStarts_[place.module];
        const usize count = program_->Module(place.module).functions.Size();
        for (uint32 function = first; function < first + count; ++function) {
            if (owners_[function] != place.index || seen[function]) {
                continue;
            }

            seen[function] = true;
            if (auto pushed = work.TryPushBack(function); !pushed) {
                return pushed;
            }
        }

        if (!FindBase(place, place)) {
            break;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptAssetUses::AppendPlaceAssets(ClassPlace place,
                                                Array<AssetId>& out) const noexcept {
    Array<bool> seen(allocator_);
    if (auto sized = seen.TryResize(owners_.Size()); !sized) {
        return sized;
    }

    Array<bool> rooted(allocator_);
    if (auto sized = rooted.TryResize(classStarts_[classStarts_.Size() - 1]); !sized) {
        return sized;
    }

    // 자기와 기반 클래스의 함수가 뿌리다. work가 작업 목록이다.
    Array<uint32> work(allocator_);
    if (auto added = RootClass(place, rooted, seen, work); !added) {
        return added;
    }

    for (usize at = 0; at < work.Size(); ++at) {
        const uint32 function = work[at];
        for (uint32 use = useStarts_[function]; use < useStarts_[function + 1]; ++use) {
            const AssetId asset = literals_[uses_[use]].asset;
            if (asset.IsNull()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(asset); !pushed) {
                return pushed;
            }
        }

        for (uint32 made = madeStarts_[function]; made < madeStarts_[function + 1]; ++made) {
            if (auto added = RootClass(made_[made], rooted, seen, work); !added) {
                return added;
            }
        }

        for (uint32 call = callStarts_[function]; call < callStarts_[function + 1]; ++call) {
            const uint32 callee = calls_[call];
            if (seen[callee] || owners_[callee] != sparks::NoBytecodeIndex) {
                continue;
            }

            seen[callee] = true;
            if (auto pushed = work.TryPushBack(callee); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
