#include "AttributeValues.h"
#include "BcEncoder.h"
#include "IrBuilder.h"
#include "LanguageNames.h"
#include "StableIdText.h"

#include <Platform/Memory.h>

// CLASS 구역(형식 버전 3 — Docs/Design/SparksRuntime.ko.md 2.1절)을 쓴다: 모듈의 class마다 기반,
// 자기 필드 배치(bank 구역 안 위치), hook(이름 하나짜리 `on X`), handler(`on 경로.이벤트` — 재진입
// 정책·await 여부), 이벤트(인자 서술자). 기반 클래스를 먼저 쓴다(verifier: 기반은 앞선 클래스).

namespace rocks::sparks::detail {

namespace {

struct ClassHookName {
    StringView name;
    BytecodeHookKind kind;
};

constexpr ClassHookName ClassHookNames[] = {
    {"Awake", BytecodeHookKind::Awake},
    {"Enable", BytecodeHookKind::Enable},
    {"Start", BytecodeHookKind::Start},
    {"Tick", BytecodeHookKind::Tick},
    {"FixedTick", BytecodeHookKind::FixedTick},
    {"LateTick", BytecodeHookKind::LateTick},
    {"Disable", BytecodeHookKind::Disable},
    {"Destroy", BytecodeHookKind::Destroy},
    {"TriggerEnter", BytecodeHookKind::TriggerEnter},
    {"TriggerExit", BytecodeHookKind::TriggerExit},
    {"CollisionEnter", BytecodeHookKind::CollisionEnter},
    {"CollisionExit", BytecodeHookKind::CollisionExit},
    {"Validate", BytecodeHookKind::Validate},
};

} // namespace

void BytecodeEncoder::AppendFieldType(StringBuilderBase& out, uint32 type) noexcept {
    // 표시 타입과 같은 모양이되 다른 모듈 선언은 타입 인자에서도 `<경로>:` 접두다(LC7a 리뷰 7 —
    // `Array<Door>`와 `Array<other:Door>`를 가른다).
    if (type == NoType || type >= c_.types_.Size()) {
        out.Append("?");
        return;
    }

    const TypeEntry& entry = c_.types_[type];
    const Symbol& symbol = c_.symbols_[entry.symbol];
    Qualify(out, entry.symbol);
    if (symbol.kind == SymbolKind::BuiltinType) {
        const StringView canonical = LanguageNames()[symbol.index].canonical;
        out.Append(canonical.IsEmpty() ? symbol.name : canonical);
    } else {
        out.Append(symbol.name);
    }

    if (entry.argumentCount != 0) {
        out.Append("<");
        for (uint32 index = 0; index < entry.argumentCount; ++index) {
            if (index != 0) {
                out.Append(", ");
            }

            AppendFieldType(out, c_.typeArguments_[entry.firstArgument + index]);
        }

        out.Append(">");
    }

    if (entry.optional) {
        out.Append("?");
    }
}

void BytecodeEncoder::AppendFieldShape(StringBuilderBase& out, uint32 type,
                                       Array<uint32>& open) noexcept {
    // 타입 표기와 같되 Sparks struct·enum 이름 뒤에 `{…}`로 선언 순 필드(`이름:형태`)·case를
    // 펼친다(형식 v6 — SparksReload 5절). 한 형태 안에서 이미 펼친 타입은 이름만이다(순환과 같은
    // struct를 여러 번 쓰는 배치의 지수 증가를 막는다 — LC7b 리뷰 2; 펼침 순서가 결정적이라 형태는
    // 여전히 배치를 가른다). checker가 표를 늘릴 수 있어 항목은 복사해 쓴다.
    if (type == NoType || type >= c_.types_.Size()) {
        out.Append("?");
        return;
    }

    const TypeEntry entry = c_.types_[type];
    const Symbol symbol = c_.symbols_[entry.symbol];
    Qualify(out, entry.symbol);
    if (symbol.kind == SymbolKind::BuiltinType) {
        const StringView canonical = LanguageNames()[symbol.index].canonical;
        out.Append(canonical.IsEmpty() ? symbol.name : canonical);
    } else {
        out.Append(symbol.name);
    }

    bool seen = false;
    for (const uint32 active : open) {
        seen = seen || active == entry.symbol;
    }

    if ((symbol.kind == SymbolKind::Struct || symbol.kind == SymbolKind::Enum) && !seen) {
        if (!open.TryPushBack(entry.symbol)) {
            Fail(ErrorCode::OutOfMemory);
            return;
        }

        out.Append("{");
        const SyntaxTree& tree = c_.trees_[symbol.module];
        const uint32 members = tree.Child(symbol.node, 3);
        bool first = true;
        if (members != NoNode && tree.Node(members).kind == SyntaxKind::List) {
            for (const uint32 member : tree.Children(members)) {
                const SyntaxKind kind = tree.Node(member).kind;
                if (kind != SyntaxKind::Field && kind != SyntaxKind::EnumCase) {
                    continue;
                }

                const uint32 memberSymbol = c_.NodeSymbol(symbol.module, tree.Child(member, 2));
                if (memberSymbol == NoSymbol) {
                    continue;
                }

                out.Append(first ? "" : ",");
                first = false;
                out.Append(c_.symbols_[memberSymbol].name);
                if (kind == SyntaxKind::Field) {
                    out.Append(":");
                    AppendFieldShape(out, checker_.FieldType(memberSymbol), open);
                }
            }
        }

        out.Append("}");
    }

    if (entry.argumentCount != 0) {
        out.Append("<");
        for (uint32 index = 0; index < entry.argumentCount; ++index) {
            if (index != 0) {
                out.Append(", ");
            }

            AppendFieldShape(out, c_.typeArguments_[entry.firstArgument + index], open);
        }

        out.Append(">");
    }

    if (entry.optional) {
        out.Append("?");
    }
}

// 필드(CLAS 필드·TYPE struct 멤버 — bank·slots는 채워져 있다) symbol의 대상 TypeId를 field에
// 싣는다(형식 9·11 — ScriptRuntime 10절·12절 EI2f8). TYPE 표 등록 실패면 false.
bool BytecodeEncoder::FieldTargets(BytecodeTypeField& field, uint32 symbol) noexcept {
    // 형식 9(ScriptRuntime 10절): 객체 필드의 대상 TypeId(엔진 타입은 schema id, Sparks
    // 클래스는 manifest TypeId). `Soft<T>?`(Scalar 3 slot)·`Soft<T>`(Scalar 2 slot) 필드는 T의
    // TypeId(12절 EI2f8a, ScriptRuntime 25장 29.30절 c3-D2).
    const uint32 nonOptional = checker_.NonOptional(checker_.FieldType(symbol));
    const uint32 generic = checker_.SymbolOf(nonOptional);
    const bool soft = field.bank == static_cast<uint8>(BytecodeBank::Scalar) &&
                      (field.slots == 2 || field.slots == 3) && generic != NoSymbol &&
                      c_.symbols_[generic].name == "Soft";
    // `Class<T>`·`Class<T>?` 필드(Scalar 1·2 slot)는 T의 TypeId(ScriptRuntime 23장 27.7절
    // g4a-D4).
    const bool classRef = field.bank == static_cast<uint8>(BytecodeBank::Scalar) &&
                          (field.slots == 1 || field.slots == 2) && generic != NoSymbol &&
                          c_.symbols_[generic].kind == SymbolKind::PreludeType &&
                          c_.symbols_[generic].name == "Class";
    // enum 필드(`E`·`E?` — Scalar 1·2 slot)는 그 enum의 TypeId(엔진 enum은 schema id,
    // Sparks enum은 manifest TypeId — 12절 EI2f8b).
    const bool enumeration =
        field.bank == static_cast<uint8>(BytecodeBank::Scalar) &&
        (field.slots == 1 || field.slots == 2) && generic != NoSymbol &&
        (c_.symbols_[generic].kind == SymbolKind::Enum ||
         (c_.symbols_[generic].kind == SymbolKind::EngineType &&
          c_.symbols_[generic].index < c_.schemas_.Size() &&
          c_.schemas_[c_.symbols_[generic].index].schema.Types()[c_.symbols_[generic].item].kind ==
              SchemaTypeKind::Enum));
    // struct 필드(`S`·`S?` — Buf 1 slot)는 그 struct의 TypeId(엔진 struct는 schema id,
    // Sparks struct는 manifest TypeId — 12절 EI2f8c).
    const bool structure =
        field.bank == static_cast<uint8>(BytecodeBank::Buf) && field.slots == 1 &&
        generic != NoSymbol &&
        (c_.symbols_[generic].kind == SymbolKind::Struct ||
         (c_.symbols_[generic].kind == SymbolKind::EngineType &&
          c_.symbols_[generic].index < c_.schemas_.Size() &&
          c_.schemas_[c_.symbols_[generic].index].schema.Types()[c_.symbols_[generic].item].kind ==
              SchemaTypeKind::Struct));
    // 목록·Set 필드(`Array<T>`·`Set<T>`와 표준 복제 컨테이너 — Buf 1 slot)는 원소 T의 대상(객체
    // 클래스· enum·struct, `Soft<A>` 원소면 A — 12절 EI2f8d1·f8d2a).
    const CollectionKind collection = checker_.CollectionOf(nonOptional).kind;
    const bool array = field.bank == static_cast<uint8>(BytecodeBank::Buf) && field.slots == 1 &&
                       (collection == CollectionKind::List || collection == CollectionKind::Set);
    // Map 필드(`Map<K, V>` — Buf 1 slot)는 키 K의 대상을 targetId에, 값 V의 대상을
    // valueTargetId에 싣는다(형식 11 — 12절 EI2f8d2b1).
    const bool map = field.bank == static_cast<uint8>(BytecodeBank::Buf) && field.slots == 1 &&
                     collection == CollectionKind::Map;
    if (map) {
        if (!FieldTarget(checker_.Argument(nonOptional, 0), field.targetId) ||
            !FieldTarget(checker_.Argument(nonOptional, 1), field.valueTargetId)) {
            return false;
        }
    } else if ((field.bank == static_cast<uint8>(BytecodeBank::Ref) && field.slots == 1) || soft ||
               classRef || enumeration || structure || array) {
        if (!FieldTarget(array ? checker_.Argument(nonOptional, 0) : nonOptional, field.targetId)) {
            return false;
        }
    }

    return true;
}

bool BytecodeEncoder::FieldTarget(uint32 type, BytecodeStableId& out) noexcept {
    // `Soft<T>`·`Class<T>`(원소 포함)의 대상은 T다.
    uint32 target = checker_.SymbolOf(type);
    if (target != NoSymbol && c_.symbols_[target].kind == SymbolKind::PreludeType &&
        (c_.symbols_[target].name == "Soft" || c_.symbols_[target].name == "Class")) {
        target = checker_.SymbolOf(checker_.Argument(type, 0));
    }

    if (target == NoSymbol) {
        return true;
    }

    if (c_.symbols_[target].kind == SymbolKind::EngineType) {
        BytecodeStableId owner;
        EngineIds(target, out, owner);
    } else if ((c_.symbols_[target].kind == SymbolKind::Class ||
                c_.symbols_[target].kind == SymbolKind::Enum ||
                c_.symbols_[target].kind == SymbolKind::Struct) &&
               target < c_.symbolIds_.Size()) {
        out = c_.symbolIds_[target];
    }

    // Sparks enum·struct는 TYPE 표에 늘 싣는다(host가 런타임 등록에 case 표·배치를 쓴다 — 12절
    // EI2f8b·f8e). TypeTable은 실패하면 원인(할당)을 이미 남겼다.
    return !((c_.symbols_[target].kind == SymbolKind::Enum ||
              c_.symbols_[target].kind == SymbolKind::Struct) &&
             TypeTable(target) == NoBytecodeIndex);
}

bool BytecodeEncoder::EncodeDeclaredTypes() noexcept {
    // 이 모듈이 선언한 enum·struct는 참조와 무관하게 TYPE 표에 싣는다(형식 12 선언 표지 — host가
    // 선언 모듈에서 등록한다, ScriptRuntime 12절 EI2f8e1). 이미 참조로 실린 것은 그대로다. SL의
    // enum·struct 선언은 모듈 최상위뿐이다(중첩 선언이 생기면 여기도 훑는다).
    const SyntaxTree& tree = c_.trees_[module_];
    const uint32 root = tree.Root();
    const uint32 declarations = root == NoNode ? NoNode : tree.Child(root, 1);
    if (declarations == NoNode) {
        return checker_.binder_.error_ == ErrorCode::None;
    }

    for (const uint32 declaration : tree.Children(declarations)) {
        const SyntaxKind kind = tree.Node(declaration).kind;
        if (kind != SyntaxKind::Struct && kind != SyntaxKind::Enum) {
            continue;
        }

        const uint32 symbol = c_.NodeSymbol(module_, tree.Child(declaration, 2));
        if (symbol != NoSymbol && TypeTable(symbol) == NoBytecodeIndex) {
            return false;
        }
    }

    return AppendMemberRanges();
}

bool BytecodeEncoder::EncodeClasses(Span<const uint64> bodies) noexcept {
    const SyntaxTree& tree = c_.trees_[module_];
    const uint32 root = tree.Root();
    const uint32 declarations = root == NoNode ? NoNode : tree.Child(root, 1);
    if (declarations == NoNode) {
        return checker_.binder_.error_ == ErrorCode::None;
    }

    // 선언 순 class 심볼과 그 노드다.
    Array<uint64> classes(checker_.allocator_); // (symbol << 32) | node
    for (const uint32 declaration : tree.Children(declarations)) {
        if (tree.Node(declaration).kind != SyntaxKind::Class) {
            continue;
        }

        const uint32 symbol = c_.NodeSymbol(module_, tree.Child(declaration, 2));
        if (symbol != NoSymbol && !classes.TryPushBack((uint64(symbol) << 32) | declaration)) {
            Fail(ErrorCode::OutOfMemory);
            return false;
        }
    }

    Array<uint32> emitted(checker_.allocator_); // classes 순번 → CLASS 표 번호(아직이면 NoIndex)
    if (!emitted.TryResize(classes.Size())) {
        Fail(ErrorCode::OutOfMemory);
        return false;
    }

    for (uint32& index : emitted) {
        index = NoBytecodeIndex;
    }

    // position의 class를 쓴다(같은 모듈 기반 먼저 — 순환은 검사기가 막았다).
    auto emit = [&](auto& self, usize position) noexcept -> uint32 {
        if (emitted[position] != NoBytecodeIndex) {
            return emitted[position];
        }

        const uint32 symbol = static_cast<uint32>(classes[position] >> 32);
        const uint32 node = static_cast<uint32>(classes[position]);
        const Symbol& entry = c_.symbols_[symbol];
        BytecodeClass stored;
        stored.name = AddString(entry.name);
        stored.id = symbol < c_.symbolIds_.Size() ? c_.symbolIds_[symbol] : BytecodeStableId{};
        // manifest `services`의 class다(형식 17 — ScriptRuntime 15장 19.3절 f2-D1).
        stored.flags = (entry.flags & SymbolFlags::Service) != 0 ? BytecodeClassService : 0;
        if (entry.base != NoSymbol) {
            const Symbol& base = c_.symbols_[entry.base];
            // 기반 TypeId(형식 9 — ScriptRuntime 10절): 엔진 기반은 schema 타입 id, Sparks 기반은
            // manifest TypeId다.
            if (base.kind == SymbolKind::EngineType) {
                BytecodeStableId owner;
                EngineIds(entry.base, stored.baseId, owner);
            } else if (entry.base < c_.symbolIds_.Size()) {
                stored.baseId = c_.symbolIds_[entry.base];
            }

            usize found = classes.Size();
            for (usize at = 0; at < classes.Size(); ++at) {
                found = static_cast<uint32>(classes[at] >> 32) == entry.base ? at : found;
            }

            if (base.kind == SymbolKind::Class && base.module == module_ &&
                found < classes.Size()) {
                stored.baseClass = self(self, found);
            } else {
                StringBuilder<128> name(checker_.allocator_);
                Qualify(name, entry.base);
                name.Append(base.name);
                if (name.HasFailed()) {
                    Fail(name.Status().Error());
                    return NoBytecodeIndex;
                }

                stored.baseName = AddString(name.View());
            }
        }

        // 자기 필드: 선언 순, bank마다 이어 붙인 위치.
        Array<char> formerScratch(checker_.allocator_);
        const uint32 members = tree.Child(node, 4);
        stored.firstField = static_cast<uint32>(out_.classFields.Size());
        stored.firstEvent = static_cast<uint32>(out_.events.Size());
        const usize firstCVar = out_.cvars.Size();
        for (const uint32 member :
             members == NoNode ? Span<const uint32>() : tree.Children(members)) {
            const SyntaxKind kind = tree.Node(member).kind;
            if (kind != SyntaxKind::Field && kind != SyntaxKind::Event) {
                continue;
            }

            const uint32 memberSymbol = c_.NodeSymbol(module_, tree.Child(member, 2));
            if (memberSymbol == NoSymbol) {
                continue;
            }

            if (kind == SyntaxKind::Field) {
                const IrLayout layout =
                    IrBuilder::Layout(checker_, checker_.FieldType(memberSymbol));
                const uint32 bank = static_cast<uint32>(layout.bank);
                BytecodeTypeField field;
                field.name = AddString(c_.symbols_[memberSymbol].name);
                field.bank = static_cast<uint8>(bank);
                field.slots = static_cast<uint8>(layout.slots);
                field.offset = stored.slots[bank];
                field.flags = checker_.IsHeldType(checker_.FieldType(memberSymbol))
                                  ? BytecodeFieldHeld
                                  : uint8(0);
                // 형식 v5(SparksReload K4): reload 필드 대응의 타입 표기(정규 표시 이름 — 다른 모듈
                // 선언은 `<경로>:` 접두)와 `@formerly` 옛 이름.
                StringBuilder<64> descriptor(checker_.allocator_);
                AppendFieldType(descriptor, checker_.FieldType(memberSymbol));
                if (descriptor.HasFailed()) {
                    Fail(descriptor.Status().Error());
                    return NoBytecodeIndex;
                }

                field.type = AddString(descriptor.View());
                // 형식 v6(SparksReload 5절): struct 배치·enum case를 펼친 형태 표기.
                StringBuilder<64> shape(checker_.allocator_);
                Array<uint32> open(checker_.allocator_);
                AppendFieldShape(shape, checker_.FieldType(memberSymbol), open);
                if (shape.HasFailed()) {
                    Fail(shape.Status().Error());
                    return NoBytecodeIndex;
                }

                field.shape = AddString(shape.View());
                const StringView former = checker_.FormerName(module_, member, formerScratch);
                field.formerName = former.IsEmpty() ? NoBytecodeIndex : AddString(former);
                // 형식 8(ScriptRuntime SR-D3): FieldId와 attribute.
                field.id = memberSymbol < c_.symbolIds_.Size() ? c_.symbolIds_[memberSymbol]
                                                               : BytecodeStableId{};
                field.attributes =
                    (checker_.HasAttribute(module_, member, "edit") ? BytecodeFieldEdit : 0u) |
                    (checker_.HasAttribute(module_, member, "save") ? BytecodeFieldSave : 0u) |
                    (checker_.HasAttribute(module_, member, "net") ? BytecodeFieldNet : 0u) |
                    ((c_.symbols_[memberSymbol].flags & SymbolFlags::Let) != 0 ? BytecodeFieldLet
                                                                               : 0u) |
                    (memberSymbol < c_.subobjectSymbols_.Size() &&
                             c_.subobjectSymbols_[memberSymbol] != 0
                         ? BytecodeFieldSubobject
                         : 0u) |
                    (checker_.HasAttribute(module_, member, "cvar") ? BytecodeFieldCVar : 0u);
                // 형식 9·11(ScriptRuntime 10절·12절): 대상 TypeId(TYPE struct 멤버와 공용).
                if (!FieldTargets(field, memberSymbol)) {
                    return NoBytecodeIndex;
                }

                // 형식 19(ScriptRuntime 21장 25.9절 d4-D2): `@cvar` 표 항목.
                if ((field.attributes & BytecodeFieldCVar) != 0 &&
                    !AddCVar(memberSymbol, member, static_cast<uint32>(out_.classFields.Size()))) {
                    return NoBytecodeIndex;
                }

                // 형식 20(ScriptRuntime 35장 32.107절 f3b-D1): `@edit` 범위 항목.
                if ((field.attributes & BytecodeFieldEdit) != 0 &&
                    !AddEditRange(memberSymbol, module_, member, BytecodeEditOwner::ClassField,
                                  static_cast<uint32>(out_.classFields.Size()))) {
                    return NoBytecodeIndex;
                }

                // 형식 27(ScriptRuntime 56장 7b-D5): 복제 필드 항목.
                if ((field.attributes & BytecodeFieldNet) != 0 &&
                    !AddNetField(memberSymbol, module_, member, BytecodeEditOwner::ClassField,
                                 static_cast<uint32>(out_.classFields.Size()))) {
                    return NoBytecodeIndex;
                }

                stored.slots[bank] = static_cast<uint16>(stored.slots[bank] + layout.slots);
                if (!out_.classFields.TryPushBack(field)) {
                    Fail(ErrorCode::OutOfMemory);
                    return NoBytecodeIndex;
                }

                ++stored.fieldCount;
                continue;
            }

            // 이벤트: 인자 서술자(선언의 매개변수 노드 — LC6a 리뷰 S6, 전체 심볼을 훑지 않는다).
            StringBuilder<128> arguments(checker_.allocator_);
            // 형식 16: 매개변수 이름(`,`로 잇는다 — `_`는 그대로, 엔진 schema 이름 — 13장 d2c1).
            StringBuilder<128> names(checker_.allocator_);
            bool first = true;
            const uint32 parameters = tree.Child(member, 3);
            for (const uint32 parameter :
                 parameters == NoNode ? Span<const uint32>() : tree.Children(parameters)) {
                if (tree.Node(parameter).kind != SyntaxKind::Parameter) {
                    continue;
                }

                arguments.Append(first ? "" : ",");
                names.Append(first ? "" : ",");
                first = false;
                AppendDescriptor(arguments, c_.NodeType(module_, tree.Child(parameter, 1)));
                const uint32 nameNode = tree.Child(parameter, 0);
                names.Append(nameNode != NoNode && tree.Node(nameNode).kind == SyntaxKind::Name
                                 ? checker_.binder_.NodeText(module_, nameNode)
                                 : StringView("_"));
            }

            if (arguments.HasFailed() || names.HasFailed()) {
                Fail(arguments.HasFailed() ? arguments.Status().Error() : names.Status().Error());
                return NoBytecodeIndex;
            }

            BytecodeEvent event;
            event.name = AddString(c_.symbols_[memberSymbol].name);
            event.arguments = first ? NoBytecodeIndex : AddString(arguments.View());
            event.parameters = first ? NoBytecodeIndex : AddString(names.View());
            // 형식 15(ScriptRuntime 13장 d2-D1): 엔진 이벤트 필드의 FieldId(발급 대기면 0).
            event.id = memberSymbol < c_.symbolIds_.Size() ? c_.symbolIds_[memberSymbol]
                                                           : BytecodeStableId{};
            if (!out_.events.TryPushBack(event)) {
                Fail(ErrorCode::OutOfMemory);
                return NoBytecodeIndex;
            }

            ++stored.eventCount;
        }

        // 초기화 함수: bodies의 class 노드 항목(함수 번호 = bodies 순번).
        for (usize index = 0; index < bodies.Size(); ++index) {
            if (static_cast<uint32>(bodies[index]) == node &&
                static_cast<uint32>(bodies[index] >> 32) == symbol) {
                stored.initializer = static_cast<uint32>(index);
            }
        }

        // hook·handler: 이 class의 handler 본문(함수 번호 = bodies 순번).
        stored.firstHook = static_cast<uint32>(out_.hooks.Size());
        stored.firstHandler = static_cast<uint32>(out_.handlers.Size());
        for (usize index = 0; index < bodies.Size(); ++index) {
            const uint32 body = static_cast<uint32>(bodies[index]);
            if (static_cast<uint32>(bodies[index] >> 32) != symbol ||
                tree.Node(body).kind != SyntaxKind::Handler) {
                continue;
            }

            const uint32 path = tree.Child(body, 2);
            const Span<const uint32> names =
                path == NoNode ? Span<const uint32>() : tree.Children(path);
            if (names.Size() == 1) {
                const StringView name = checker_.TokenText(module_, names[0]);
                bool hook = false;
                for (const ClassHookName& entry : ClassHookNames) {
                    if (entry.name == name) {
                        BytecodeHook hookEntry;
                        hookEntry.kind = entry.kind;
                        hookEntry.function = static_cast<uint32>(index);
                        // `@tick` 인자(형식 14 — 검사가 받은 값만, 표지 비트·phase 순번이 같다).
                        const TypeChecker::TickAttribute tick =
                            checker_.TickAttributeOf(module_, body);
                        hookEntry.tickFlags = tick.flags;
                        hookEntry.tickPhase = static_cast<BytecodeTickPhase>(tick.phase);
                        hookEntry.tickInterval = tick.interval;
                        hookEntry.tickPriority = tick.priority;
                        // 재진입 정책(형식 18): 검사(S0816·S0817)가 물리 hook·await 함수만
                        // 표지를 받는다.
                        hookEntry.reentry = checker_.HasAttribute(module_, body, "skipWhileBusy")
                                                ? BytecodeReentry::SkipWhileBusy
                                            : checker_.HasAttribute(module_, body, "restart")
                                                ? BytecodeReentry::Restart
                                                : BytecodeReentry::None;
                        hook = true;
                        if (!out_.hooks.TryPushBack(hookEntry)) {
                            Fail(ErrorCode::OutOfMemory);
                            return NoBytecodeIndex;
                        }
                    }
                }

                if (hook) {
                    ++stored.hookCount;
                    continue;
                }
            }

            // `on 경로.이벤트`: 마지막 이름이 이벤트, 앞이 경로(`this`는 그대로).
            StringBuilder<128> joined(checker_.allocator_);
            for (usize at = 0; at + 1 < names.Size(); ++at) {
                joined.Append(at == 0 ? "" : ".").Append(checker_.TokenText(module_, names[at]));
            }

            if (joined.HasFailed()) {
                Fail(joined.Status().Error());
                return NoBytecodeIndex;
            }

            BytecodeHandler handler;
            // 경로 참조(R7): 마디마다 필드·문맥 참조(`this`는 마디가 없다). 하나라도 풀지
            // 못하면(widget 경로 — 연동 단계) 경로를 비우고 이벤트 참조도 두지 않는다(실행 중
            // 연결하지 않는다).
            handler.firstPath = static_cast<uint32>(out_.handlerPaths.Size());
            bool resolved = true;
            for (usize at = 0; at + 1 < names.Size() && resolved; ++at) {
                // `this`와 prelude 값 원천(`CVars` — 21-EI5d 25.6절 d3-D2)은 마디가 없다.
                if (tree.Node(names[at]).kind == SyntaxKind::This ||
                    checker_.IsPreludeEventSource(module_, names[at])) {
                    continue;
                }

                const uint32 segment = c_.NodeSymbol(module_, names[at]);
                const SymbolKind segmentKind =
                    segment == NoSymbol ? SymbolKind::BuiltinType : c_.symbols_[segment].kind;
                const bool field =
                    segmentKind == SymbolKind::Field || segmentKind == SymbolKind::EngineField;
                if (!field && segmentKind != SymbolKind::ContextName) {
                    resolved = false;
                    break;
                }

                const uint32 ref =
                    SymbolRef(field ? BytecodeRefKind::Field : BytecodeRefKind::Context, segment);
                if (!out_.handlerPaths.TryPushBack(ref)) {
                    Fail(ErrorCode::OutOfMemory);
                    return NoBytecodeIndex;
                }

                ++handler.pathCount;
            }

            const uint32 event =
                names.IsEmpty() ? NoSymbol : c_.NodeSymbol(module_, names[names.Size() - 1]);
            handler.element = checker_.HandlerElementEvent(module_, tree.Child(body, 2));
            const bool changed =
                handler.element == BytecodeElementEvent::None && !names.IsEmpty() &&
                checker_.TokenText(module_, names[names.Size() - 1]) == "Changed" &&
                !checker_.IsPreludeEventSource(module_, names[0]);
            if (!resolved) {
                static_cast<void>(out_.handlerPaths.TryResize(handler.firstPath));
                handler.pathCount = 0;
            } else if (!changed && handler.element == BytecodeElementEvent::None &&
                       event != NoSymbol) {
                handler.eventRef = SymbolRef(BytecodeRefKind::Event, event);
            }

            handler.path = AddString(joined.View());
            handler.event =
                AddString(names.IsEmpty() ? StringView()
                                          : checker_.TokenText(module_, names[names.Size() - 1]));
            handler.function = static_cast<uint32>(index);
            handler.awaits = checker_.ContainsAwait(module_, tree.Child(body, 4)) ? 1 : 0;
            handler.reentry = checker_.HasAttribute(module_, body, "skipWhileBusy")
                                  ? BytecodeReentry::SkipWhileBusy
                              : checker_.HasAttribute(module_, body, "restart")
                                  ? BytecodeReentry::Restart
                                  : BytecodeReentry::None;
            if (!out_.handlers.TryPushBack(handler)) {
                Fail(ErrorCode::OutOfMemory);
                return NoBytecodeIndex;
            }

            ++stored.handlerCount;
        }

        if (checker_.binder_.error_ != ErrorCode::None ||
            !AppendClassNatives(symbol, node, stored)) {
            return NoBytecodeIndex;
        }

        const uint32 index = static_cast<uint32>(out_.classes.Size());
        if (!out_.classes.TryPushBack(stored)) {
            Fail(ErrorCode::OutOfMemory);
            return NoBytecodeIndex;
        }

        for (usize at = firstCVar; at < out_.cvars.Size(); ++at) {
            out_.cvars[at].classIndex = index;
        }

        if (!AppendEditorButtons(node, index) || !AppendRpcs(node, index)) {
            return NoBytecodeIndex;
        }

        emitted[position] = index;
        return index;
    };
    for (usize position = 0;
         position < classes.Size() && checker_.binder_.error_ == ErrorCode::None; ++position) {
        emit(emit, position);
    }

    return checker_.binder_.error_ == ErrorCode::None;
}

namespace {

BytecodeEditNumberKind RangeKind(const NumericInfo& numeric) noexcept {
    return numeric.kind == NumericKind::Signed     ? BytecodeEditNumberKind::Int
           : numeric.kind == NumericKind::Unsigned ? BytecodeEditNumberKind::UInt
                                                   : BytecodeEditNumberKind::Float;
}

// 범위 값의 bit다. 정수는 정확한 값(int64 bit·uint64), 실수는 double bit다(f3b-D3).
uint64 RangeBits(BytecodeEditNumberKind kind, const ConstantValue& value) noexcept {
    if (kind != BytecodeEditNumberKind::Float) {
        return value.negative ? 0 - value.magnitude : value.magnitude;
    }

    return platform::BitCast<uint64>(BoundOf(value));
}

} // namespace

bool BytecodeEncoder::AddNetField(uint32 symbol, uint32 module, uint32 declaration,
                                  BytecodeEditOwner owner, uint32 field) noexcept {
    const uint32 type = checker_.FieldType(symbol);
    TypeChecker::NetFieldAttribute attribute;
    if (!checker_.NetAttributeOf(module, declaration, type, attribute) || !attribute.readable) {
        return Fail(ErrorCode::InvalidArgument); // 검사를 통과한 선언이다(계약 위반)
    }

    BytecodeNetField net;
    net.owner = owner;
    net.condition = attribute.condition;
    net.field = field;
    net.flags = attribute.predicted ? BytecodeNetPredicted : uint8(0);
    if (attribute.hasRange) {
        net.flags |= BytecodeNetRange;
        net.rangeKind = RangeKind(checker_.Numeric(checker_.NonOptional(type)));
        net.min = RangeBits(net.rangeKind, attribute.minimum);
        net.max = RangeBits(net.rangeKind, attribute.maximum);
    }

    net.precision = attribute.precision;
    net.maxCount = attribute.maxCount;
    net.maxElementBytes = attribute.maxElementBytes;
    if (!attribute.group.IsEmpty()) {
        net.group = AddDecodedString(attribute.group, false);
    }

    Array<BytecodeNetField>& table =
        owner == BytecodeEditOwner::ClassField ? out_.netFields : memberNets_;
    if (auto pushed = table.TryPushBack(net); !pushed) {
        return Fail(pushed.Error());
    }

    return checker_.binder_.error_ == ErrorCode::None;
}

bool BytecodeEncoder::AddEditRange(uint32 symbol, uint32 module, uint32 declaration,
                                   BytecodeEditOwner owner, uint32 field) noexcept {
    const NumericInfo numeric = checker_.Numeric(checker_.FieldType(symbol));
    if (numeric.kind == NumericKind::None) {
        return true; // 숫자 아닌 필드의 범위는 검사가 거부했다
    }

    TypeChecker::EditRangeAttribute attribute;
    if (!checker_.EditRangeOf(module, declaration, numeric.kind != NumericKind::Float, attribute)) {
        return true; // 범위 없는 `@edit`
    }

    if (!attribute.readable) {
        Fail(ErrorCode::InvalidArgument); // 검사를 통과한 선언이다(계약 위반)
        return false;
    }

    BytecodeEditRange range;
    range.owner = owner;
    range.field = field;
    range.kind = RangeKind(numeric);
    range.flags = static_cast<uint8>((attribute.hasMin ? BytecodeEditMinSet : 0u) |
                                     (attribute.hasMax ? BytecodeEditMaxSet : 0u));
    range.min = attribute.hasMin ? RangeBits(range.kind, attribute.min) : 0;
    range.max = attribute.hasMax ? RangeBits(range.kind, attribute.max) : 0;
    Array<BytecodeEditRange>& table =
        owner == BytecodeEditOwner::ClassField ? out_.editRanges : memberRanges_;
    if (auto pushed = table.TryPushBack(range); !pushed) {
        Fail(pushed.Error());
        return false;
    }

    return true;
}

bool BytecodeEncoder::AppendEditorButtons(uint32 node, uint32 index) noexcept {
    const SyntaxTree& tree = c_.trees_[module_];
    const uint32 members = tree.Child(node, 4);
    for (const uint32 member : members == NoNode ? Span<const uint32>() : tree.Children(members)) {
        if (tree.Node(member).kind != SyntaxKind::Function ||
            !checker_.HasAttribute(module_, member, "editorButton")) {
            continue;
        }

        const uint32 method = c_.NodeSymbol(module_, tree.Child(member, 2));
        const uint32* body = method == NoSymbol ? nullptr : functionIndex_.Find(uint64(method));
        if (body == nullptr) {
            return Fail(ErrorCode::InvalidArgument); // 검사를 통과한 메서드다(계약 위반)
        }

        BytecodeEditorButton button;
        button.classIndex = index;
        button.function = *body;
        button.id = method < c_.symbolIds_.Size() ? c_.symbolIds_[method] : BytecodeStableId{};
        if (auto pushed = out_.editorButtons.TryPushBack(button); !pushed) {
            return Fail(pushed.Error());
        }
    }

    return true;
}

bool BytecodeEncoder::AppendRpcs(uint32 node, uint32 index) noexcept {
    const SyntaxTree& tree = c_.trees_[module_];
    const uint32 members = tree.Child(node, 4);
    const usize first = out_.rpcs.Size();
    for (const uint32 member : members == NoNode ? Span<const uint32>() : tree.Children(members)) {
        if (tree.Node(member).kind != SyntaxKind::Function) {
            continue;
        }

        const uint32 method = c_.NodeSymbol(module_, tree.Child(member, 2));
        if (method == NoSymbol || checker_.RpcTarget(method).IsEmpty()) {
            continue;
        }

        const uint32* body = functionIndex_.Find(uint64(method));
        if (body == nullptr) {
            return Fail(ErrorCode::InvalidArgument); // 검사를 통과한 메서드다(계약 위반)
        }

        if (!AddRpc(method, *body, index, first)) {
            return false;
        }
    }

    return true;
}

bool BytecodeEncoder::AddRpc(uint32 method, uint32 body, uint32 index, usize first) noexcept {
    TypeChecker::RpcFunctionAttribute attribute;
    const Symbol entry = c_.symbols_[method];
    if (!checker_.RpcAttributeOf(method, attribute) || !attribute.readable ||
        entry.signature == NoSignature) {
        return Fail(ErrorCode::InvalidArgument); // 검사를 통과한 선언이다(계약 위반)
    }

    BytecodeRpc rpc;
    rpc.classIndex = index;
    rpc.function = body;
    rpc.target = attribute.target;
    rpc.flags =
        static_cast<uint8>((attribute.reliable ? BytecodeRpcReliable : 0u) |
                           (attribute.skipOwner ? BytecodeRpcSkipOwner : 0u) |
                           ((entry.flags & SymbolFlags::Override) != 0 ? BytecodeRpcOverride : 0u));
    rpc.rateLimit = attribute.rateLimit;
    rpc.burst = attribute.burst;
    if (!attribute.validator.IsEmpty()) {
        rpc.validator = AddString(attribute.validator);
    }

    const Signature signature = c_.signatures_[entry.signature];
    uint32 refs = 0;
    for (uint32 at = 0; at < signature.parameterCount; ++at) {
        const uint32 type = c_.signatureParameters_[signature.firstParameter + at];
        const IrLayout layout = IrBuilder::Layout(checker_, type);
        if (layout.bank != IrBank::Ref) {
            continue;
        }

        constexpr uint32 WordBits = 64;
        for (uint32 slot = 0; slot < layout.slots && refs < BytecodeFrameSlots; ++slot, ++refs) {
            rpc.requiredRefs[refs / WordBits] |=
                checker_.IsOptional(type) ? 0 : uint64(1) << (refs % WordBits);
        }
    }

    rpc.signature = RpcSignature(method);
    if (auto pushed = out_.rpcs.TryPushBack(rpc); !pushed) {
        return Fail(pushed.Error());
    }

    // 함수 번호 순이다(verifier — 이 클래스의 항목 안에서만 옮긴다).
    for (usize at = out_.rpcs.Size() - 1; at > first && out_.rpcs[at - 1].function > body; --at) {
        out_.rpcs[at] = out_.rpcs[at - 1];
        out_.rpcs[at - 1] = rpc;
    }

    return checker_.binder_.error_ == ErrorCode::None;
}

uint32 BytecodeEncoder::RpcSignature(uint32 method) noexcept {
    const uint32 stored = c_.symbols_[method].signature;
    if (stored == NoSignature) {
        Fail(ErrorCode::InvalidArgument); // 검사를 통과한 선언이다(계약 위반)
        return NoBytecodeIndex;
    }

    StringBuilder<128> shape(checker_.allocator_);
    const Signature signature = c_.signatures_[stored];
    for (uint32 at = 0; at < signature.parameterCount; ++at) {
        shape.Append(at == 0 ? "" : ", ");
        Array<uint32> open(checker_.allocator_);
        AppendFieldShape(shape, c_.signatureParameters_[signature.firstParameter + at], open);
    }

    if (shape.HasFailed()) {
        Fail(shape.Status().Error());
        return NoBytecodeIndex;
    }

    return AddString(shape.View());
}

bool BytecodeEncoder::AppendMemberRanges() noexcept {
    if (checker_.binder_.error_ != ErrorCode::None) {
        return false;
    }

    for (const BytecodeEditRange& range : memberRanges_) {
        if (auto pushed = out_.editRanges.TryPushBack(range); !pushed) {
            Fail(pushed.Error());
            return false;
        }
    }

    for (const BytecodeNetField& net : memberNets_) {
        if (auto pushed = out_.netFields.TryPushBack(net); !pushed) {
            Fail(pushed.Error());
            return false;
        }
    }

    memberRanges_.Clear();
    memberNets_.Clear();
    return true;
}

bool BytecodeEncoder::MemberRangesFlushed() noexcept {
    if (!memberRanges_.IsEmpty() || !memberNets_.IsEmpty()) {
        Fail(ErrorCode::InvalidArgument); // AppendMemberRanges 뒤에 붙은 범위다(계약 위반)
        return false;
    }

    return true;
}

bool BytecodeEncoder::AppendClassNatives(uint32 symbol, uint32 node,
                                         BytecodeClass& stored) noexcept {
    const SyntaxTree& tree = c_.trees_[module_];
    stored.firstNative = static_cast<uint32>(out_.classNatives.Size());
    auto push = [&](BytecodeClassNativeKind kind, const BytecodeStableId& owner,
                    const BytecodeStableId& function, uint32 body, uint32 descriptor,
                    uint32 member) noexcept {
        // 같은 클래스 안에서 function은 하나다(verifier). IR-D14 interface를 다시 쓰는 class는
        // S0329가, C++이 구현한 조상 interface는 아래 collect가 막으므로 겹침은 계약 위반이다.
        for (usize at = stored.firstNative; at < out_.classNatives.Size(); ++at) {
            if (out_.classNatives[at].function.high == function.high &&
                out_.classNatives[at].function.low == function.low) {
                return Fail(ErrorCode::InvalidArgument);
            }
        }

        BytecodeClassNative native;
        native.kind = kind;
        native.owner = owner;
        native.function = function;
        native.body = body;
        native.descriptor = descriptor;
        native.member = member;
        if (!out_.classNatives.TryPushBack(native)) {
            return Fail(ErrorCode::OutOfMemory);
        }

        ++stored.nativeCount;
        return true;
    };
    auto bodyOf = [&](uint32 method) noexcept {
        const uint32* found = functionIndex_.Find(uint64(method));
        return found == nullptr ? NoBytecodeIndex : *found;
    };

    // Override: 이 class가 선언한 메서드 가운데 재정의 사슬이 엔진 함수에 닿는 것(Sparks 재정의를
    // 다시 재정의한 것도 그 엔진 함수의 ID로 — host가 사슬을 합칠 때 파생 것이 이긴다).
    const uint32 members = tree.Child(node, 4);
    for (const uint32 member : members == NoNode ? Span<const uint32>() : tree.Children(members)) {
        if (tree.Node(member).kind != SyntaxKind::Function) {
            continue;
        }

        const uint32 method = c_.NodeSymbol(module_, tree.Child(member, 2));
        const uint32 engine =
            method == NoSymbol ? NoSymbol : checker_.OverriddenEngineFunction(method);
        const uint32 body = engine == NoSymbol ? NoBytecodeIndex : bodyOf(method);
        if (body == NoBytecodeIndex) {
            continue;
        }

        BytecodeStableId id;
        BytecodeStableId owner;
        EngineIds(engine, id, owner);
        // schema reader가 타입·함수의 id를 필수로 본다(빈 ID는 계약 위반 — 조용히 빼지 않는다).
        if (id.IsZero() || owner.IsZero()) {
            return Fail(ErrorCode::InvalidArgument);
        }

        // 컴파일한 엔진 시그니처다(형식 22 — host가 등록 때 지금 엔진 시그니처와 대조한다, 44장
        // 33.10.2 d-D3a).
        const uint32 descriptor = HostDescriptor(BytecodeRefKind::NativeFunction, engine);
        if (descriptor == NoBytecodeIndex) {
            return false;
        }

        if (!push(BytecodeClassNativeKind::Override, owner, id, body, descriptor,
                  NoBytecodeIndex)) {
            return false;
        }
    }

    // Interface: 이 class와 Sparks 기반 class들이 base 목록에 쓴 엔진 interface(조상 포함 — 엔진
    // 사슬이 C++로 구현한 조상에서 멈춘다, 41장 33.8.5)의 함수마다 — (a) 구현이 이 class의 메서드면
    // 그 본문, (b) 이 class가 처음 쓴 interface이고 구현을 Sparks 기반에서 물려받았으면
    // NoIndex(host가 기반 사슬에서 잇는다), (c) 그 밖은 기반 class의 항목이 이미 있다. 구현이
    // 없거나 엔진 함수인 class는 S0324가 막으므로 계약 위반이다(33.8.5a).
    const uint32 engineBase = checker_.binder_.EngineBaseOf(symbol);
    Array<uint32> own(checker_.allocator_);       // 이 class가 쓴 interface(조상 포함)
    Array<uint32> inherited(checker_.allocator_); // Sparks 기반 class가 쓴 interface(조상 포함)
    auto contains = [](const Array<uint32>& list, uint32 value) noexcept {
        for (const uint32 item : list) {
            if (item == value) {
                return true;
            }
        }

        return false;
    };
    auto collect = [&](uint32 classSymbol, Array<uint32>& out) noexcept {
        const Symbol& classEntry = c_.symbols_[classSymbol];
        for (uint32 index = 1; index < classEntry.baseCount; ++index) {
            uint32 interfaceSymbol = c_.symbolBases_[classEntry.firstBase + index];
            for (uint32 step = 0; interfaceSymbol != NoSymbol && step < c_.symbols_.Size();
                 ++step) {
                const Symbol& entry = c_.symbols_[interfaceSymbol];
                if (entry.kind != SymbolKind::EngineType || entry.index >= c_.schemas_.Size() ||
                    c_.schemas_[entry.index].schema.Types()[entry.item].kind !=
                        SchemaTypeKind::Interface) {
                    break;
                }

                if (engineBase != NoSymbol &&
                    checker_.binder_.EngineImplementer(engineBase, interfaceSymbol) != NoSymbol) {
                    break; // C++ 구현이 맡는다(조상도 같다)
                }

                if (!contains(out, interfaceSymbol)) {
                    if (auto pushed = out.TryPushBack(interfaceSymbol); !pushed) {
                        return Fail(pushed.Error());
                    }
                }

                interfaceSymbol = entry.base;
            }
        }

        return true;
    };
    if (!collect(symbol, own)) {
        return false;
    }

    for (uint32 at = c_.symbols_[symbol].base, step = 0;
         at != NoSymbol && step < c_.symbols_.Size() && c_.symbols_[at].kind == SymbolKind::Class;
         at = c_.symbols_[at].base, ++step) {
        if (!collect(at, inherited)) {
            return false;
        }
    }

    const Array<uint32>* const lists[] = {&own, &inherited};
    for (const Array<uint32>* list : lists) {
        for (const uint32 interfaceSymbol : *list) {
            if (list == &inherited && contains(own, interfaceSymbol)) {
                continue; // own에서 봤다
            }

            const Symbol& entry = c_.symbols_[interfaceSymbol];
            const BindingSchema& schema = c_.schemas_[entry.index].schema;
            const SchemaType& type = schema.Types()[entry.item];
            BytecodeStableId owner;
            BytecodeStableId unused;
            EngineIds(interfaceSymbol, owner, unused);
            const bool first = list == &own && !contains(inherited, interfaceSymbol);
            for (uint32 function = type.firstFunction;
                 function < type.firstFunction + type.functionCount; ++function) {
                const SchemaFunction& required = schema.Functions()[function];
                const uint32 implementation =
                    checker_.binder_.FindMemberInChain(symbol, schema.Text(required.name));
                if (implementation == NoSymbol ||
                    c_.symbols_[implementation].kind != SymbolKind::Method) {
                    return Fail(ErrorCode::InvalidArgument); // S0324가 막는다(계약 위반)
                }

                const bool declared = c_.symbols_[implementation].owner == symbol;
                if (!declared && !first) {
                    continue;
                }

                const uint32 body = declared ? bodyOf(implementation) : NoBytecodeIndex;
                if (declared && body == NoBytecodeIndex) {
                    continue;
                }

                const BytecodeStableId id = detail::ParseStableIdHex(schema.Text(required.id));
                if (id.IsZero() || owner.IsZero()) {
                    return Fail(ErrorCode::InvalidArgument); // 위와 같다(계약 위반)
                }

                // interface 함수의 엔진 서술자와 구현 메서드의 Sparks 이름이다(형식 23 — host가
                // 등록 때 지금 엔진 시그니처와 대조하고, NoIndex body는 이 이름으로 기반 사슬에서
                // 잇는다, ScriptRuntime 45장 33.11 e-D1).
                const uint32 engine =
                    checker_.binder_.FindMemberInChain(interfaceSymbol, schema.Text(required.name));
                if (engine == NoSymbol) {
                    return Fail(ErrorCode::InvalidArgument); // schema 함수는 멤버다(계약 위반)
                }

                const uint32 descriptor = HostDescriptor(BytecodeRefKind::NativeFunction, engine);
                const uint32 member = AddString(schema.Text(required.name));
                if (descriptor == NoBytecodeIndex || member == NoBytecodeIndex) {
                    return false;
                }

                if (!push(BytecodeClassNativeKind::Interface, owner, id, body, descriptor,
                          member)) {
                    return false;
                }
            }
        }
    }

    // 클래스가 처음 쓴 엔진 interface(형식 23 — Sparks 기반이 이미 쓴 것은 기반 타입 표에 있다).
    // host가 타입 구현 표에 ScriptImplemented 항목으로 싣는다(함수 없는 표지 interface 포함).
    stored.firstInterface = static_cast<uint32>(out_.classInterfaces.Size());
    for (const uint32 interfaceSymbol : own) {
        if (contains(inherited, interfaceSymbol)) {
            continue;
        }

        BytecodeStableId id;
        BytecodeStableId unused;
        EngineIds(interfaceSymbol, id, unused);
        if (id.IsZero()) {
            return Fail(ErrorCode::InvalidArgument); // 위와 같다(계약 위반)
        }

        if (auto pushed = out_.classInterfaces.TryPushBack(id); !pushed) {
            return Fail(pushed.Error());
        }

        ++stored.interfaceCount;
    }

    return checker_.binder_.error_ == ErrorCode::None;
}

bool BytecodeEncoder::AddCVar(uint32 symbol, uint32 declaration, uint32 field) noexcept {
    TypeChecker::CVarAttribute attribute;
    if (!checker_.CVarAttributeOf(module_, declaration, attribute)) {
        Fail(ErrorCode::InvalidArgument); // 검사를 통과한 선언이다(계약 위반)
        return false;
    }

    BytecodeCVar cvar;
    cvar.field = field;
    cvar.name = AddDecodedString(attribute.name, false);
    cvar.help = AddDecodedString(attribute.help, false);
    const uint32 type = checker_.FieldType(symbol);
    cvar.kind = type == checker_.boolType_    ? BytecodeCVarKind::Bool
                : type == checker_.intType_   ? BytecodeCVarKind::Int
                : type == checker_.floatType_ ? BytecodeCVarKind::Float
                                              : BytecodeCVarKind::String;
    cvar.rangeFlags = static_cast<uint8>((attribute.hasMin ? BytecodeCVarMinSet : 0u) |
                                         (attribute.hasMax ? BytecodeCVarMaxSet : 0u));
    cvar.min = attribute.min;
    cvar.max = attribute.max;
    // 기본값은 초기값 상수(없으면 zero value)다.
    const ConstantValue value = checker_.FieldConstant(symbol);
    const bool integer = value.kind == ConstantValue::Kind::Integer;
    switch (cvar.kind) {
    case BytecodeCVarKind::Bool:
        cvar.defaultValue = value.kind == ConstantValue::Kind::Bool && value.boolean ? 1 : 0;
        break;
    case BytecodeCVarKind::Int:
        cvar.defaultValue = !integer ? 0 : value.negative ? 0 - value.magnitude : value.magnitude;
        break;
    case BytecodeCVarKind::Float: {
        const double magnitude = static_cast<double>(value.magnitude);
        const double number = integer ? (value.negative ? -magnitude : magnitude)
                              : value.kind == ConstantValue::Kind::Float ? value.real
                                                                         : 0.0;
        cvar.defaultValue = platform::BitCast<uint64>(number);
        break;
    }
    default:
        cvar.defaultValue = value.kind == ConstantValue::Kind::String
                                ? AddDecodedString(value.text, false)
                                : AddString(StringView());
        break;
    }

    if (checker_.binder_.error_ != ErrorCode::None) {
        return false;
    }

    if (auto pushed = out_.cvars.TryPushBack(cvar); !pushed) {
        Fail(pushed.Error());
        return false;
    }

    return true;
}

} // namespace rocks::sparks::detail
