#include <SparksCompiler/LanguageCatalog.h>

#include "CompilationChecker.h"
#include "LanguageNames.h"
#include "PreludeMembers.h"
#include "TypeChecker.h"

// 이벤트·hook 선언 규칙이다(Docs/Design/SparksLanguage 3.12절): hook 이름·인자(S0803–S0805),
// handler 자리(S0804), 중복(S0806), `on` 경로 해석(S0807–S0810), `emit`(S0811), 이벤트 호출
// (S0812), 확장 이벤트(S0813–S0815), 재진입 표시(S0816·S0817), LevelScript(S0801). Rules 단계
// (LC3)에서만 돈다.

namespace rocks::sparks::detail {

namespace {

// 재진입 표시 attribute 이름이다(SD11).
constexpr StringView SkipWhileBusyAttribute = "skipWhileBusy";
constexpr StringView RestartAttribute = "restart";

} // namespace

uint32 TypeChecker::EngineSymbol(StringView name) const noexcept {
    return binder_.FindName(SpaceKey(NameSpaceKind::Engine, 0), name);
}

bool TypeChecker::ContainsAwait(uint32 module, uint32 node) noexcept {
    const SyntaxTree& tree = compilation_.trees_[module];
    if (node == NoNode) {
        return false;
    }

    Array<uint32> pending(allocator_);
    if (auto pushed = pending.TryPushBack(node); !pushed) {
        binder_.error_ = pushed.Error();
        return false;
    }

    while (!pending.IsEmpty()) {
        const uint32 current = pending.TryPopBack().Value(); // 비어 있지 않다
        const SyntaxNode& entry = tree.Node(current);
        if (entry.kind == SyntaxKind::Await ||
            (entry.kind == SyntaxKind::Try && (entry.flags & SyntaxFlags::Await) != 0)) {
            return true;
        }

        for (const uint32 child : tree.Children(current)) {
            if (child == NoNode) {
                continue;
            }

            if (auto pushed = pending.TryPushBack(child); !pushed) {
                binder_.error_ = pushed.Error();
                return false;
            }
        }
    }

    return false;
}

bool TypeChecker::IsPreludeEventSource(uint32 module, uint32 segment) const noexcept {
    const Compilation& c = compilation_;
    const uint32 symbol = segment == NoNode ? NoSymbol : c.NodeSymbol(module, segment);
    return symbol != NoSymbol && c.symbols_[symbol].kind == SymbolKind::PreludeValue &&
           PreludeOwnerHasEvents(c.symbols_[symbol].name);
}

bool TypeChecker::HasChanged(uint32 field) const noexcept {
    const Symbol& entry = compilation_.symbols_[field];
    if (entry.kind == SymbolKind::Field) {
        return (entry.flags & SymbolFlags::Let) == 0 || IsNetCollection(entry.type);
    }

    if (entry.kind == SymbolKind::EngineField) {
        return compilation_.schemas_[entry.index].schema.Fields()[entry.item].changed;
    }

    return false;
}

BytecodeElementEvent TypeChecker::ElementEventOf(uint32 field, StringView name) const noexcept {
    const Symbol& entry = compilation_.symbols_[field];
    const CollectionInfo collection =
        entry.kind == SymbolKind::Field ? CollectionOf(entry.type) : CollectionInfo{};
    for (uint8 at = 1; at < static_cast<uint8>(BytecodeElementEvent::Count); ++at) {
        const auto event = static_cast<BytecodeElementEvent>(at);
        if (name == BytecodeElementEventName(event) && HasElementEvent(collection, event)) {
            return event;
        }
    }

    return BytecodeElementEvent::None;
}

BytecodeElementEvent TypeChecker::HandlerElementEvent(uint32 module, uint32 path) const noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[module];
    const uint32 count = path == NoNode ? 0 : tree.Node(path).childCount;
    if (count < 2) {
        return BytecodeElementEvent::None;
    }

    const uint32 last = tree.Child(path, count - 1);
    const uint32 field = c.NodeSymbol(module, tree.Child(path, count - 2));
    return field == NoSymbol || tree.Node(last).kind != SyntaxKind::Name
               ? BytecodeElementEvent::None
               : ElementEventOf(field, TokenText(module, last));
}

uint32 TypeChecker::FindExtensionEvent(uint32 module, uint32 target, StringView name,
                                       uint32* hiddenModule, uint32* otherModule) const noexcept {
    const Compilation& c = compilation_;
    const Span<const ImportResolution> imports = c.ModuleImports(module);
    uint32 found = NoSymbol;
    for (const uint32 event : extensionEvents_) {
        const Symbol& entry = c.symbols_[event];
        if (entry.owner != target || entry.name != name) {
            continue;
        }

        bool visible = entry.module == module;
        for (const ImportResolution& import : imports) {
            visible = visible || import.module == entry.module;
        }

        if (visible && found == NoSymbol) {
            found = event;
            continue;
        }

        if (visible) {
            if (otherModule != nullptr && *otherModule == NoModule &&
                entry.module != c.symbols_[found].module) {
                *otherModule = entry.module;
            }

            continue;
        }

        if (hiddenModule != nullptr && *hiddenModule == NoModule) {
            *hiddenModule = entry.module;
        }
    }

    if (found != NoSymbol && hiddenModule != nullptr) {
        *hiddenModule = NoModule; // 보이는 것이 있으면 import 누락이 아니다
    }

    return found;
}

uint32 TypeChecker::FindEvent(uint32 module, uint32 type, StringView name, uint32* hiddenModule,
                              uint32* otherModule, bool engineOnly) noexcept {
    if (type == NoType) {
        return NoSymbol;
    }

    const uint32 member = FindMember(NonOptional(type), name);
    if (member != NoSymbol) {
        const SymbolKind kind = compilation_.symbols_[member].kind;
        if (kind == SymbolKind::EngineEvent ||
            (!engineOnly && (kind == SymbolKind::Event || kind == SymbolKind::LanguageEvent))) {
            return member;
        }
    }

    const uint32 symbol = SymbolOf(NonOptional(type));
    uint32 target = NoSymbol;
    if (binder_.EngineChainHas(symbol, binder_.actor_)) {
        target = binder_.actor_;
    } else if (symbol != NoSymbol && symbol == EngineSymbol("World")) {
        target = symbol;
    }

    if (target == NoSymbol) {
        return NoSymbol;
    }

    const uint32 extension = FindExtensionEvent(module, target, name, hiddenModule, otherModule);
    if (extension != NoSymbol) {
        binder_.NoteUse(module, extension);
    }

    return extension;
}

uint32 TypeChecker::MemberExtensionEvent(const CheckContext& context, uint32 node, uint32 type,
                                         StringView name) noexcept {
    const uint32 symbol = SymbolOf(NonOptional(type));
    uint32 target = NoSymbol;
    if (binder_.EngineChainHas(symbol, binder_.actor_)) {
        target = binder_.actor_;
    } else if (symbol != NoSymbol && symbol == EngineSymbol("World")) {
        target = symbol;
    }

    if (target == NoSymbol) {
        return NoSymbol;
    }

    uint32 other = NoModule;
    const uint32 event = FindExtensionEvent(context.module, target, name, nullptr, &other);
    if (event == NoSymbol) {
        return NoSymbol;
    }

    binder_.NoteUse(context.module, event);
    if (other != NoModule) {
        ReportAmbiguousExtension(context, node, event, other);
        return AmbiguousExtension;
    }

    return event;
}

void TypeChecker::AppendModuleDisplay(StringBuilderBase& out, uint32 from,
                                      uint32 module) const noexcept {
    // import에 쓰는 경로다: 다른 패키지의 모듈은 패키지 이름을 앞에 붙인다(3.4절).
    const Compilation& c = compilation_;
    const uint32 package = c.modules_[module].package;
    if (package != c.modules_[from].package) {
        out.Append(c.packages_[package].manifest.Name()).Append(".");
    }

    out.Append(c.Text(c.modules_[module].importPath));
}

void TypeChecker::ReportAmbiguousExtension(const CheckContext& context, uint32 node, uint32 event,
                                           uint32 otherModule) noexcept {
    const Compilation& c = compilation_;
    const Symbol& entry = c.symbols_[event];
    // 두 import 모두 그 이름을 쓰려던 것이다(S0714 연쇄 방지).
    for (const uint32 candidate : extensionEvents_) {
        const Symbol& other = c.symbols_[candidate];
        if (other.module == otherModule && other.owner == entry.owner && other.name == entry.name) {
            binder_.NoteUse(context.module, candidate);
        }
    }

    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    message.AppendFormat("Extension event '{}.{}' is declared in both '",
                         c.symbols_[entry.owner].name, entry.name);
    AppendModuleDisplay(message, context.module, entry.module);
    message.Append("' and '");
    AppendModuleDisplay(message, context.module, otherModule);
    message.Append("'.");
    if (binder_.Succeeded(message)) {
        Report(context, DiagnosticCode::DuplicateExtensionEvent, node, message.View(),
               "An extension event name has one meaning in a module.",
               "Rename one of them, or import only one of the modules.");
    }
}

void TypeChecker::CheckHandlerParameters(const CheckContext& context, uint32 handler,
                                         StringView eventName, Span<const uint32> expected,
                                         DiagnosticCode code) noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[context.module];
    const uint32 parameters = tree.Child(handler, 3);
    if (parameters == NoNode || tree.Node(parameters).kind != SyntaxKind::List) {
        return;
    }

    usize index = 0;
    for (const uint32 parameter : tree.Children(parameters)) {
        if (tree.Node(parameter).kind != SyntaxKind::Parameter) {
            continue;
        }

        const uint32 nameNode = tree.Child(parameter, 0);
        const uint32 typeNode = tree.Child(parameter, 1);
        if (index >= expected.Size()) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("'{}' passes {} argument{}.", eventName, expected.Size(),
                                 expected.Size() == 1 ? "" : "s");
            if (binder_.Succeeded(message)) {
                Report(context, code, nameNode != NoNode ? nameNode : parameter, message.View(),
                       "A handler declares the arguments it needs from the front of the list.",
                       "Remove the extra parameters.");
            }

            return;
        }

        const uint32 type = typeNode == NoNode ? NoType : c.NodeType(context.module, typeNode);
        if (type != NoType && expected[index] != NoType && type != expected[index]) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("Parameter {} of '{}' has the type '", index + 1, eventName);
            AppendDisplayType(message, expected[index]);
            message.Append("'.");
            StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
            fix.Append("Write '");
            AppendDisplayType(fix, expected[index]);
            fix.Append("'.");
            if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
                Report(context, code, typeNode, message.View(),
                       "Handler parameter types match the arguments exactly.", fix.View());
            }
        }

        ++index;
    }
}

void TypeChecker::CheckReentrancy(const CheckContext& context, uint32 node, bool allowed,
                                  bool awaits, uint32 reportNode) noexcept {
    const SyntaxTree& tree = compilation_.trees_[context.module];
    const uint32 attributes = tree.Child(node, 1);
    uint32 count = 0;
    if (attributes != NoNode && tree.Node(attributes).kind == SyntaxKind::List) {
        for (const uint32 attribute : tree.Children(attributes)) {
            if (tree.Node(attribute).kind != SyntaxKind::Attribute) {
                continue;
            }

            const StringView name = TokenText(context.module, attribute);
            if (name != SkipWhileBusyAttribute && name != RestartAttribute) {
                continue;
            }

            ++count;
            if (count > 1) {
                Report(context, DiagnosticCode::MisplacedReentrancyPolicy, attribute,
                       "A handler has one reentrancy policy.",
                       "'@skipWhileBusy' drops new events while it waits; '@restart' cancels and "
                       "starts again.",
                       "Keep one of them.");
            } else if (!allowed) {
                Report(context, DiagnosticCode::MisplacedReentrancyPolicy, attribute,
                       "A reentrancy policy is only for event handlers and physics hooks.",
                       "Lifecycle hooks, 'Changed' handlers and functions are never re-entered.",
                       "Remove the attribute.");
            } else if (!awaits) {
                Report(context, DiagnosticCode::MisplacedReentrancyPolicy, attribute,
                       "This handler does not wait, so it has no reentrancy policy.",
                       "A handler that does not 'await' always finishes before the next event.",
                       "Remove the attribute.");
            }
        }
    }

    if (allowed && awaits && count == 0) {
        Report(context, DiagnosticCode::MissingReentrancyPolicy, reportNode,
               "A handler that waits needs a reentrancy policy.",
               "While it waits, the same source can raise the event again.",
               "Add '@skipWhileBusy' to drop those events, or '@restart' to start again.");
    }
}

void TypeChecker::CheckHook(const CheckContext& context, uint32 handler, uint32 nameNode,
                            Array<StringView>& seen) noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[context.module];
    const StringView name = TokenText(context.module, nameNode);
    const LanguageHook* hook = nullptr;
    for (const LanguageHook& entry : LanguageHooks()) {
        if (entry.name == name) {
            hook = &entry;
        }
    }

    if (hook == nullptr) {
        // 자기 class의 이벤트를 hook 형태로 받으려 했는지, 비슷한 hook 이름이 있는지 본다.
        const uint32 member =
            context.owner == NoSymbol ? NoSymbol : binder_.FindMemberInChain(context.owner, name);
        if (member != NoSymbol && c.symbols_[member].kind == SymbolKind::Event) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("'{}' is an event of this class, not a hook.", name);
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::UnknownHook, nameNode, message.View(),
                       "A class does not handle its own events; it already knows when it raises "
                       "them.",
                       "Call the function you need where the event is raised.");
            }

            return;
        }

        const StringView best = SimilarHook(name);

        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("'{}' is not a lifecycle hook.", name);
        StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
        if (best.IsEmpty()) {
            fix.Append("Use a hook such as 'on Start()', or name the event source, as in "
                       "'on Owner.Destroyed()'.");
        } else {
            fix.AppendFormat("Write 'on {}(...)'.", best);
        }

        if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
            Report(context, DiagnosticCode::UnknownHook, nameNode, message.View(),
                   "'on X()' with one name is a lifecycle hook; events are handled as "
                   "'on Source.Event()'.",
                   fix.View());
        }

        return;
    }

    const bool physics = hook->parameters == HookParameters::Trigger ||
                         hook->parameters == HookParameters::Collision;
    if (physics && binder_.EngineChainHas(context.owner, EngineSymbol("LevelScript"))) {
        Report(context, DiagnosticCode::LevelScriptPhysicsHook, handler,
               "A LevelScript cannot declare physics hooks.",
               "A LevelScript has no colliders. Place a trigger actor and handle its event.",
               "Handle the trigger actor's event, as in 'on GateTrigger.TriggerEntered(other: "
               "Actor) { ... }'.");
        return;
    }

    if (physics && !binder_.EngineChainHas(context.owner, binder_.component_) &&
        !binder_.EngineChainHas(context.owner, binder_.actor_)) {
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("'{}' is only for components and actors.", name);
        if (binder_.Succeeded(message)) {
            Report(context, DiagnosticCode::HookUnavailable, nameNode, message.View(),
                   "Physics hooks come from the colliders of the object's own actor.",
                   "Handle an actor's event instead, as in 'on Gate.TriggerEntered(...)'.");
        }

        return;
    }

    for (const StringView previous : seen) {
        if (previous == name) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("Hook '{}' is declared twice in this class.", name);
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::DuplicateHandler, nameNode, message.View(),
                       "A class declares each hook once; base and derived classes add up.",
                       "Merge the two hooks.");
            }

            return;
        }
    }

    if (auto pushed = seen.TryPushBack(name); !pushed) {
        binder_.error_ = pushed.Error();
        return;
    }

    uint32 expected[2] = {NoType, NoType};
    usize expectedCount = 0;
    switch (hook->parameters) {
    case HookParameters::Tick:
        expected[0] = floatType_;
        expectedCount = 1;
        break;
    case HookParameters::Trigger:
        expected[0] = TypeOfSymbol(binder_.actor_);
        expected[1] = TypeOfSymbol(EngineSymbol("PrimitiveComponent"));
        expectedCount = 2;
        break;
    case HookParameters::Collision:
        expected[0] = TypeOfSymbol(binder_.actor_);
        expected[1] = TypeOfSymbol(EngineSymbol("HitResult"));
        expectedCount = 2;
        break;
    case HookParameters::None:
        break;
    }

    CheckHandlerParameters(context, handler, name, Span<const uint32>(expected, expectedCount),
                           DiagnosticCode::HookSignature);
    CheckReentrancy(context, handler, physics,
                    ContainsAwait(context.module, tree.Child(handler, 4)), nameNode);
}

void TypeChecker::CheckPathHandler(const CheckContext& context, uint32 handler) noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[context.module];
    const uint32 path = tree.Child(handler, 2);
    const Span<const uint32> segments = tree.Children(path);
    const usize count = segments.Size();
    const uint32 last = segments[count - 1];

    const uint32 first = segments[0];
    if (count == 1) {
        Report(context, DiagnosticCode::UnknownEventSource, first, "'this' is not an event.",
               "A handler names a hook, or a source and its event.",
               "Write 'on this.Event()' in an actor class.");
        return;
    }

    if (tree.Node(last).kind != SyntaxKind::Name) {
        return; // 구문 오류
    }

    const StringView name = TokenText(context.module, last);
    auto unknownSource = [&](uint32 at, StringView message, StringView explanation) noexcept {
        Report(context, DiagnosticCode::UnknownEventSource, at, message, explanation,
               "Use a field, 'Owner', 'World', or 'this' in an actor class.");
    };
    // 객체 타입 필드 뒤 둘째 마디의 필드와, 그 필드의 원소 이벤트다(`on Target.Items.ItemAdded`).
    auto innerField = [&](uint32 objectType) noexcept {
        return tree.Node(segments[1]).kind == SyntaxKind::Name
                   ? FindMember(NonOptional(objectType), TokenText(context.module, segments[1]))
                   : NoSymbol;
    };
    auto innerElementEvent = [&](uint32 objectType) noexcept {
        const uint32 inner =
            IsObjectType(NonOptional(objectType)) ? innerField(objectType) : NoSymbol;
        if (inner == NoSymbol || c.symbols_[inner].kind != SymbolKind::Field) {
            return BytecodeElementEvent::None;
        }

        static_cast<void>(FieldType(inner)); // 추론한 타입까지 정한다
        return ElementEventOf(inner, name);
    };
    uint32 event = NoSymbol;
    uint32 hidden = NoModule;
    uint32 other = NoModule;
    uint32 element = NoType; // 배열 소스의 원소 타입
    uint32 watched = NoType; // 원소 이벤트가 있는 필드의 타입
    BytecodeElementEvent elementEvent = BytecodeElementEvent::None;
    // 발행자의 클래스다(14.7절). 자기 묶음(`this`, component의 `Owner`)이면 이 클래스다.
    uint32 publisher = NoSymbol;
    bool changed = false;
    if (tree.Node(first).kind == SyntaxKind::This) {
        if (!binder_.EngineChainHas(context.owner, binder_.actor_)) {
            unknownSource(first, "'this' has events only in an actor class.",
                          "A component handles its actor's events through 'Owner'.");
            return;
        }

        if (count != 2) {
            unknownSource(segments[1], "Write 'on this.Event()'.",
                          "An event path names a source and one event.");
            return;
        }

        publisher = context.owner;
        event = FindEvent(context.module, TypeOfSymbol(context.owner), name, &hidden, &other, true);
    } else if (tree.Node(first).kind == SyntaxKind::Name) {
        const uint32 symbol = c.NodeSymbol(context.module, first);
        if (symbol == NoSymbol) {
            return; // 이름 해석이 알렸다
        }

        const Symbol& entry = c.symbols_[symbol];
        const uint32 widgetController = binder_.widgetController_;
        if (entry.kind == SymbolKind::ContextName && entry.name == "World") {
            if (count != 2) {
                unknownSource(segments[1], "Write 'on World.Event()'.",
                              "An event path names a source and one event.");
                return;
            }

            event = FindEvent(context.module, TypeOfSymbol(EngineSymbol("World")), name, &hidden,
                              &other, false);
        } else if (entry.kind == SymbolKind::PreludeValue && PreludeOwnerHasEvents(entry.name)) {
            // prelude 값의 언어 이벤트다(`on CVars.Changed()` — 21-EI5d 25.6절 d3-D1). `Changed`
            // 예약은 필드·상수 원천의 규칙이라 여기서는 이벤트 멤버를 찾는다.
            if (count != 2) {
                StringBuilder<CompilationMessageInlineBytes> message(allocator_);
                message.AppendFormat("Write 'on {}.Event()'.", entry.name);
                if (binder_.Succeeded(message)) {
                    unknownSource(segments[1], message.View(),
                                  "An event path names a source and one event.");
                }

                return;
            }

            const uint32 member = binder_.FindName(SpaceKey(NameSpaceKind::Members, symbol), name);
            if (member != NoSymbol && c.symbols_[member].kind == SymbolKind::LanguageEvent) {
                event = member;
            }
        } else if (entry.kind == SymbolKind::EngineField && entry.name == "Widget" &&
                   binder_.EngineChainHas(entry.owner, widgetController)) {
            if (count != 3) {
                unknownSource(segments[1], "Write 'on Widget.Name.Event()'.",
                              "A widget event names one child widget of the widget asset.");
                return;
            }

            // widget 이름·이벤트는 WidgetAsset schema와 대조한다(연동 단계). 재진입은 판정한다.
            CheckReentrancy(context, handler, true,
                            ContainsAwait(context.module, tree.Child(handler, 4)), path);
            return;
        } else if (entry.kind == SymbolKind::Field || entry.kind == SymbolKind::EngineField) {
            const uint32 fieldType =
                entry.kind == SymbolKind::Field ? FieldType(symbol) : entry.type;
            if (fieldType == NoType) {
                return;
            }

            if (count == 2 && name == ChangedEventName) {
                if (!HasChanged(symbol)) {
                    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
                    message.AppendFormat("Field '{}' has no 'Changed' event.", entry.name);
                    if (binder_.Succeeded(message)) {
                        Report(context, DiagnosticCode::ChangedUnavailable, last, message.View(),
                               "'Changed' exists for 'var' fields of scripts and engine fields "
                               "marked as changed in the binding schema.",
                               "Handle a field declared with 'var'.");
                    }

                    return;
                }

                changed = true;
            } else if (count == 2 && ElementEventOf(symbol, name) != BytecodeElementEvent::None) {
                elementEvent = ElementEventOf(symbol, name);
                watched = fieldType;
                changed = true;
            } else if (count == 2) {
                uint32 type = NonOptional(fieldType);
                // 표준 복제 컨테이너는 원소 객체의 이벤트를 묶어 받지 않는다(SL 14.5절).
                if (IsLanguage(type, "Array")) {
                    element = Argument(type, 0);
                    type = element;
                }

                const bool ownBundle = entry.kind == SymbolKind::EngineField &&
                                       entry.owner == binder_.component_ && entry.name == "Owner";
                publisher = ownBundle ? context.owner : SymbolOf(type);
                event = FindEvent(context.module, type, name, &hidden, &other, false);
            } else if (count == 3 && (name == ChangedEventName ||
                                      innerElementEvent(fieldType) != BytecodeElementEvent::None)) {
                const uint32 inner = innerField(fieldType);
                const SymbolKind innerKind =
                    inner == NoSymbol ? SymbolKind::BuiltinType : c.symbols_[inner].kind;
                const bool languageField = innerKind == SymbolKind::LanguageField;
                if (!languageField &&
                    (!IsObjectType(NonOptional(fieldType)) ||
                     (innerKind != SymbolKind::Field && innerKind != SymbolKind::EngineField))) {
                    unknownSource(segments[1], "This is not a field of the object.",
                                  "'on A.B.Changed()' names a field B of the object in field A.");
                    return;
                }

                elementEvent = innerElementEvent(fieldType);
                watched = elementEvent == BytecodeElementEvent::None ? NoType : FieldType(inner);
                if (!HasChanged(inner)) {
                    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
                    message.AppendFormat("Field '{}' has no 'Changed' event.",
                                         c.symbols_[inner].name);
                    if (binder_.Succeeded(message)) {
                        Report(context, DiagnosticCode::ChangedUnavailable, last, message.View(),
                               "'Changed' exists for 'var' fields of scripts and engine fields "
                               "marked as changed in the binding schema.",
                               "Handle a field declared with 'var'.");
                    }

                    return;
                }

                changed = true;
            } else {
                unknownSource(segments[1], "An event path has one source before the event.",
                              "Write 'on Field.Event()' or 'on Field.Value.Changed()'.");
                return;
            }
        } else if (entry.kind == SymbolKind::Const && count == 2 && name == ChangedEventName) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("Constant '{}' has no 'Changed' event.", entry.name);
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::ChangedUnavailable, last, message.View(),
                       "A constant never changes.", "Handle a field declared with 'var'.");
            }

            return;
        } else {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("'{}' is not an event source.", entry.name);
            if (binder_.Succeeded(message)) {
                unknownSource(first, message.View(),
                              "An event source is a field, 'Owner', 'World', or 'this' in an "
                              "actor class.");
            }

            return;
        }
    } else {
        return; // 구문 오류
    }

    if (event != NoSymbol && other != NoModule) {
        ReportAmbiguousExtension(context, last, event, other);
        return;
    }

    if (!changed && event == NoSymbol) {
        if (hidden != NoModule) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("Extension event '{}' is declared in module '", name);
            AppendModuleDisplay(message, context.module, hidden);
            message.Append("', which is not imported here.");
            StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
            fix.Append("Add 'import ");
            AppendModuleDisplay(fix, context.module, hidden);
            fix.Append(";'.");
            if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
                Report(context, DiagnosticCode::ExtensionEventNotImported, last, message.View(),
                       "Extension events are used only from modules that import their module "
                       "directly.",
                       fix.View());
            }

            return;
        }

        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("No event '{}' here.", name);
        if (binder_.Succeeded(message)) {
            Report(context, DiagnosticCode::UnknownEvent, last, message.View(),
                   "Events come from the class or engine type of the source, and actor and World "
                   "extension events.",
                   "Check the event name.");
        }

        return;
    }

    // 인자: 배열 소스는 원소 하나가 앞에 온다. Changed와 Reset은 인자가 없다. 그 밖의 원소 이벤트는
    // 원소(Map이면 키와 값)를 받고, 전달할 때 파괴됐을 수 있는 객체는 `T?`다(56장 7b-D21).
    Array<uint32> expected(allocator_);
    if (elementEvent != BytecodeElementEvent::None && elementEvent != BytecodeElementEvent::Reset) {
        const uint32 parts = CollectionOf(watched).kind == CollectionKind::Map ? 2 : 1;
        for (uint32 part = 0; part < parts; ++part) {
            const uint32 type = Argument(watched, part);
            if (type == NoType) {
                return; // 타입 인자의 오류는 이미 알렸다
            }

            if (auto pushed = expected.TryPushBack(IsObjectType(type) ? MakeOptional(type) : type);
                !pushed) {
                binder_.error_ = pushed.Error();
                return;
            }
        }
    }

    if (element != NoType) {
        if (auto pushed = expected.TryPushBack(element); !pushed) {
            binder_.error_ = pushed.Error();
            return;
        }
    }

    if (!changed) {
        const uint32 signature = c.symbols_[event].signature;
        if (signature != NoSignature) {
            const Signature& entry = c.signatures_[signature];
            for (uint32 index = 0; index < entry.parameterCount; ++index) {
                if (auto pushed =
                        expected.TryPushBack(c.signatureParameters_[entry.firstParameter + index]);
                    !pushed) {
                    binder_.error_ = pushed.Error();
                    return;
                }
            }
        }
    }

    CheckHandlerParameters(context, handler, name, expected.View(),
                           DiagnosticCode::HandlerSignature);
    // 권한 이벤트(`@authorityOnly`·server 발행)의 handler 본문은 권한 구역이다(3.15절).
    if (!changed) {
        const Symbol& resolved = c.symbols_[event];
        const bool authority =
            (resolved.kind == SymbolKind::Event &&
             HasAttribute(resolved.module, resolved.node, "authorityOnly")) ||
            (resolved.kind == SymbolKind::EngineEvent &&
             c.schemas_[resolved.index].schema.Events()[resolved.item].publisher ==
                 SchemaPublisher::Server);
        if (authority) {
            const uint64 key = (uint64(context.module) << 32) | handler;
            if (auto pushed = authorityHandlers_.TryPushBack(key); !pushed) {
                binder_.error_ = pushed.Error();
                return;
            }

            if (IsReplicatedClass(publisher)) {
                if (auto pushed = replicatedAuthorityHandlers_.TryPushBack(key); !pushed) {
                    binder_.error_ = pushed.Error();
                    return;
                }
            }
        }
    }
    // 코드 생성이 handler 경로 참조(SparksRuntime 2.3절 — R7)를 낼 수 있게 이벤트와 안쪽 필드
    // 심볼을 기록한다(첫 마디는 이름 해석이 이미 기록했다).
    if (!changed && event != NoSymbol) {
        binder_.SetNodeSymbol(context.module, last, event);
    }

    if (changed && count == 3 && tree.Node(segments[1]).kind == SyntaxKind::Name) {
        const uint32 owner = c.NodeSymbol(context.module, first);
        const uint32 ownerType = owner == NoSymbol ? NoType
                                 : c.symbols_[owner].kind == SymbolKind::Field
                                     ? FieldType(owner)
                                     : c.symbols_[owner].type;
        const uint32 inner =
            ownerType == NoType
                ? NoSymbol
                : FindMember(NonOptional(ownerType), TokenText(context.module, segments[1]));
        if (inner != NoSymbol) {
            binder_.SetNodeSymbol(context.module, segments[1], inner);
        }
    }

    CheckReentrancy(context, handler, !changed,
                    ContainsAwait(context.module, tree.Child(handler, 4)), path);
}

bool TypeChecker::SamePath(uint32 leftModule, uint32 left, uint32 rightModule,
                           uint32 right) const noexcept {
    const SyntaxTree& leftTree = compilation_.trees_[leftModule];
    const SyntaxTree& rightTree = compilation_.trees_[rightModule];
    const Span<const uint32> a = leftTree.Children(left);
    const Span<const uint32> b = rightTree.Children(right);
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        const SyntaxKind kind = leftTree.Node(a[index]).kind;
        if (kind != rightTree.Node(b[index]).kind) {
            return false;
        }

        if (kind == SyntaxKind::Name &&
            TokenText(leftModule, a[index]) != TokenText(rightModule, b[index])) {
            return false;
        }
    }

    return true;
}

void TypeChecker::CheckHandlers(const CheckContext& context, uint32 typeNode) noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[context.module];
    const bool isClass = tree.Node(typeNode).kind == SyntaxKind::Class;
    const uint32 members = tree.Child(typeNode, isClass ? 4 : 3);
    if (members == NoNode || tree.Node(members).kind != SyntaxKind::List) {
        return;
    }

    if (context.owner == NoSymbol ||
        (c.symbols_[context.owner].flags & SymbolFlags::Incomplete) != 0) {
        return; // 기반을 해석하지 못한 class(3.9절 연쇄 방지)
    }

    const bool lifecycle =
        isClass && (c.symbols_[context.owner].flags & SymbolFlags::Lifecycle) != 0;
    Array<StringView> hooks(allocator_);
    for (const uint32 member : tree.Children(members)) {
        if (binder_.error_ != ErrorCode::None) {
            return;
        }

        const SyntaxNode& entry = tree.Node(member);
        if (entry.kind == SyntaxKind::Function) {
            CheckReentrancy(context, member, false, false, NoNode);
            continue;
        }

        if (entry.kind == SyntaxKind::Event) {
            const uint32 nameNode = tree.Child(member, 2);
            if (nameNode != NoNode && TokenText(context.module, nameNode) == ChangedEventName) {
                Report(context, DiagnosticCode::ChangedUnavailable, nameNode,
                       "'Changed' is a reserved event name.",
                       "'X.Changed' always means a change of field X.",
                       "Choose another event name.");
            }

            continue;
        }

        if (entry.kind != SyntaxKind::Handler) {
            continue;
        }

        const uint32 path = tree.Child(member, 2);
        if (path == NoNode || tree.Node(path).kind != SyntaxKind::EventPath ||
            tree.Node(path).childCount == 0) {
            continue;
        }

        if (!lifecycle) {
            Report(context, DiagnosticCode::HookUnavailable, path,
                   "Hooks and event handlers are only in lifecycle classes.",
                   "Components, actors, world services and widget controllers receive hooks "
                   "and events.",
                   "Derive the class from 'ScriptableComponent' or another lifecycle type.");
            continue;
        }

        const uint32 first = tree.Child(path, 0);
        if (tree.Node(path).childCount == 1 && tree.Node(first).kind == SyntaxKind::Name) {
            CheckHook(context, member, first, hooks);
        } else {
            CheckPathHandler(context, member);
        }
    }

    if (!lifecycle) {
        return;
    }

    // 같은 경로를 class 계층에서 둘 선언하면 나중 것이 S0806이다(기반 체인 → 이 class 순).
    struct Declared {
        uint32 module;
        uint32 path;
    };
    Array<Declared> earlier(allocator_);
    Array<uint32> chain(allocator_);
    uint32 step = 0;
    for (uint32 base = c.symbols_[context.owner].base;
         base != NoSymbol && c.symbols_[base].kind == SymbolKind::Class && step < c.symbols_.Size();
         base = c.symbols_[base].base, ++step) {
        if (auto pushed = chain.TryPushBack(base); !pushed) {
            binder_.error_ = pushed.Error();
            return;
        }
    }

    for (usize index = chain.Size(); index > 0; --index) {
        const Symbol& base = c.symbols_[chain[index - 1]];
        const SyntaxTree& baseTree = c.trees_[base.module];
        const uint32 baseMembers = baseTree.Child(base.node, 4);
        if (baseMembers == NoNode || baseTree.Node(baseMembers).kind != SyntaxKind::List) {
            continue;
        }

        for (const uint32 member : baseTree.Children(baseMembers)) {
            const uint32 path = baseTree.Node(member).kind == SyntaxKind::Handler
                                    ? baseTree.Child(member, 2)
                                    : NoNode;
            if (path != NoNode && baseTree.Node(path).kind == SyntaxKind::EventPath &&
                baseTree.Node(path).childCount > 1) {
                if (auto pushed = earlier.TryPushBack(Declared{base.module, path}); !pushed) {
                    binder_.error_ = pushed.Error();
                    return;
                }
            }
        }
    }

    for (const uint32 member : tree.Children(members)) {
        const uint32 path =
            tree.Node(member).kind == SyntaxKind::Handler ? tree.Child(member, 2) : NoNode;
        if (path == NoNode || tree.Node(path).kind != SyntaxKind::EventPath ||
            tree.Node(path).childCount < 2) {
            continue;
        }

        const uint32 head = tree.Child(path, 0);
        if (tree.Node(head).kind == SyntaxKind::Name &&
            c.NodeSymbol(context.module, head) == NoSymbol) {
            continue; // 해석하지 못한 원천(이름 해석이 알렸다)
        }

        bool duplicate = false;
        for (const Declared& previous : earlier) {
            duplicate = duplicate || SamePath(previous.module, previous.path, context.module, path);
        }

        if (duplicate) {
            Report(context, DiagnosticCode::DuplicateHandler, path,
                   "This event is already handled in this class or a base class.",
                   "An event path is handled once in a class hierarchy; derived classes change "
                   "the behavior by overriding a function that the handler calls.",
                   "Remove this handler, or override the function that the base handler calls.");
        }

        if (auto pushed = earlier.TryPushBack(Declared{context.module, path}); !pushed) {
            binder_.error_ = pushed.Error();
            return;
        }
    }
}

uint32 TypeChecker::ResolveEmit(const CheckContext& context, uint32 node) noexcept {
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[context.module];
    const uint32 path = tree.Child(node, 0);
    if (path == NoNode || tree.Node(path).kind != SyntaxKind::EventPath ||
        tree.Node(path).childCount == 0) {
        return NoSignature;
    }

    const Span<const uint32> segments = tree.Children(path);
    const uint32 first = segments[0];
    if (segments.Size() == 1) {
        if (tree.Node(first).kind == SyntaxKind::This) {
            Report(context, DiagnosticCode::UnknownEventSource, first, "'this' is not an event.",
                   "'emit' names an event, or a target and its event.",
                   "Write 'emit Event(...)' or 'emit this.Event(...)' in an actor class.");
            return NoSignature;
        }

        if (tree.Node(first).kind != SyntaxKind::Name) {
            return NoSignature;
        }

        const uint32 symbol = c.NodeSymbol(context.module, first);
        if (symbol == NoSymbol) {
            return NoSignature; // 이름 해석이 알렸다
        }

        const Symbol& entry = c.symbols_[symbol];
        if (entry.kind == SymbolKind::Event && entry.owner == context.owner) {
            return entry.signature;
        }

        if (entry.kind == SymbolKind::Event || entry.kind == SymbolKind::EngineEvent) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("'{}' is not declared in this class, so it cannot be raised here.",
                                 entry.name);
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::EmitNotAllowed, first, message.View(),
                       "An event is raised only in the class that declares it; engine events "
                       "are raised by the engine.",
                       "Call a function of the declaring class that raises it.");
            }

            return NoSignature;
        }

        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("'{}' is not an event.", entry.name);
        if (binder_.Succeeded(message)) {
            Report(context, DiagnosticCode::UnknownEvent, first, message.View(),
                   "'emit' raises an event declared with 'event'.", "Check the event name.");
        }

        return NoSignature;
    }

    if (segments.Size() > 2) {
        Report(context, DiagnosticCode::UnknownEventSource, segments[1],
               "An event is raised on one target.",
               "'emit target.Event(...)' names a local name, a parameter or a field.",
               "Store the target in a local name first.");
        return NoSignature;
    }

    const uint32 last = segments[1];
    if (tree.Node(last).kind != SyntaxKind::Name) {
        return NoSignature;
    }

    const StringView name = TokenText(context.module, last);
    uint32 type = NoType;
    if (tree.Node(first).kind == SyntaxKind::This) {
        if (!binder_.EngineChainHas(context.owner, binder_.actor_)) {
            Report(context, DiagnosticCode::UnknownEventSource, first,
                   "'emit this.Event()' is only in an actor class.",
                   "It raises an actor extension event on the class's own actor.",
                   "Raise it on the actor, as in 'emit Owner.Event(...)'.");
            return NoSignature;
        }

        type = TypeOfSymbol(context.owner);
    } else if (tree.Node(first).kind == SyntaxKind::Name) {
        const uint32 symbol = c.NodeSymbol(context.module, first);
        if (symbol == NoSymbol) {
            return NoSignature;
        }

        const Symbol& entry = c.symbols_[symbol];
        switch (entry.kind) {
        case SymbolKind::Local:
        case SymbolKind::Parameter:
        case SymbolKind::EngineField:
            type = entry.type;
            break;
        case SymbolKind::Field:
            type = FieldType(symbol);
            break;
        case SymbolKind::ContextName:
            type = entry.name == "World" ? TypeOfSymbol(EngineSymbol("World")) : NoType;
            break;
        default:
            break;
        }

        if (type == NoType) {
            if (entry.kind != SymbolKind::Local && entry.kind != SymbolKind::Parameter &&
                entry.kind != SymbolKind::Field && entry.kind != SymbolKind::EngineField) {
                StringBuilder<CompilationMessageInlineBytes> message(allocator_);
                message.AppendFormat("'{}' is not an event target.", entry.name);
                if (binder_.Succeeded(message)) {
                    Report(context, DiagnosticCode::UnknownEventSource, first, message.View(),
                           "'emit target.Event(...)' names an actor or the World.",
                           "Use a local name, a parameter or a field that holds an actor.");
                }
            }

            return NoSignature;
        }

        // await 뒤의 객체 지역 이름(3.11절)과 `?` 타입은 발행할 수 없다.
        if ((entry.kind == SymbolKind::Local || entry.kind == SymbolKind::Parameter) &&
            context.module == staleModule_ && first < staleRead_.Size() && staleRead_[first] != 0 &&
            IsObjectType(type) && !IsOptional(type)) {
            ReportStaleRead(context, first);
            return NoSignature;
        }

        if (IsOptional(type)) {
            Report(context, DiagnosticCode::MayBeNull, first,
                   "The value may be null, so an event cannot be raised on it.",
                   "A value whose type has '?' is null when the object is gone or missing.",
                   "Check it first with 'if (let x = value) { emit x.Event(...); }'.");
            return NoSignature;
        }
    } else {
        return NoSignature;
    }

    const uint32 symbol = SymbolOf(type);
    uint32 target = NoSymbol;
    if (binder_.EngineChainHas(symbol, binder_.actor_)) {
        target = binder_.actor_;
    } else if (symbol != NoSymbol && symbol == EngineSymbol("World")) {
        target = symbol;
    }

    uint32 hidden = NoModule;
    uint32 other = NoModule;
    const uint32 extension =
        target == NoSymbol ? NoSymbol
                           : FindExtensionEvent(context.module, target, name, &hidden, &other);
    if (extension != NoSymbol) {
        binder_.NoteUse(context.module, extension);
        binder_.SetNodeSymbol(context.module, last, extension); // IR 내림이 읽는다
        if (other != NoModule) {
            ReportAmbiguousExtension(context, last, extension, other);
            return NoSignature;
        }

        return c.symbols_[extension].signature;
    }

    const uint32 member = FindMember(type, name);
    if (target == NoSymbol ||
        (member != NoSymbol && (c.symbols_[member].kind == SymbolKind::Event ||
                                c.symbols_[member].kind == SymbolKind::EngineEvent))) {
        Report(context, DiagnosticCode::EmitNotAllowed, last,
               "Only actor and World extension events are raised on a target.",
               "Member events are raised by the class that declares them, and engine events by "
               "the engine.",
               "Call a function of the target that raises the event.");
        return NoSignature;
    }

    if (hidden != NoModule) {
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("Extension event '{}' is declared in module '", name);
        AppendModuleDisplay(message, context.module, hidden);
        message.Append("', which is not imported here.");
        StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
        fix.Append("Add 'import ");
        AppendModuleDisplay(fix, context.module, hidden);
        fix.Append(";'.");
        if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
            Report(context, DiagnosticCode::ExtensionEventNotImported, last, message.View(),
                   "Extension events are used only from modules that import their module "
                   "directly.",
                   fix.View());
        }

        return NoSignature;
    }

    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    message.AppendFormat("No extension event '{}' for this target.", name);
    if (binder_.Succeeded(message)) {
        Report(context, DiagnosticCode::UnknownEvent, last, message.View(),
               "'emit target.Event(...)' raises an extension event declared as "
               "'event Actor.Event(...)' or 'event World.Event(...)'.",
               "Check the event name.");
    }

    return NoSignature;
}

bool TypeChecker::DependsOn(uint32 package, uint32 dependency) noexcept {
    // 의존 패키지 전체(전이)다. 순환은 S1107이 알렸고 방문 표시로 멈춘다.
    const Compilation& c = compilation_;
    Array<uint8> visited(allocator_);
    Array<uint32> pending(allocator_);
    if (auto resized = visited.TryResize(c.packages_.Size()); !resized) {
        binder_.error_ = resized.Error();
        return false;
    }

    for (uint8& flag : visited) {
        flag = 0;
    }

    if (auto pushed = pending.TryPushBack(package); !pushed) {
        binder_.error_ = pushed.Error();
        return false;
    }

    while (!pending.IsEmpty()) {
        const uint32 current = pending.TryPopBack().Value(); // 비어 있지 않다
        const PackageManifest& manifest = c.packages_[current].manifest;
        for (const ManifestName& name : manifest.Dependencies()) {
            const uint32 next = c.FindPackage(manifest.Text(name));
            if (next == NoPackage || visited[next] != 0) {
                continue;
            }

            if (next == dependency) {
                return true;
            }

            visited[next] = 1;
            if (auto pushed = pending.TryPushBack(next); !pushed) {
                binder_.error_ = pushed.Error();
                return false;
            }
        }
    }

    return false;
}

void TypeChecker::CheckExtensionEvents() noexcept {
    const Compilation& c = compilation_;
    for (const uint32 event : extensionEvents_) {
        if (binder_.error_ != ErrorCode::None) {
            return;
        }

        const Symbol& entry = c.symbols_[event];
        const SyntaxTree& tree = c.trees_[entry.module];
        CheckContext context;
        context.module = entry.module;
        if (entry.owner == NoSymbol) {
            const uint32 target = tree.Child(entry.node, 2);
            Report(context, DiagnosticCode::ExtensionEventTarget,
                   target == NoNode ? entry.nameNode : target,
                   "Extension events are declared on 'Actor' or 'World'.",
                   "Other objects declare events as members of their class.",
                   "Write 'event Actor.Name(...)' or 'event World.Name(...)'.");
            continue;
        }

        if (entry.name == ChangedEventName) {
            Report(context, DiagnosticCode::ChangedUnavailable, entry.nameNode,
                   "'Changed' is a reserved event name.",
                   "'X.Changed' always means a change of field X.", "Choose another event name.");
            continue;
        }

        const uint32 member = binder_.FindMemberInChain(entry.owner, entry.name);
        if (member != NoSymbol && c.symbols_[member].kind == SymbolKind::EngineEvent) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("'{}' is already an event of '{}'.", entry.name,
                                 c.symbols_[entry.owner].name);
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::DuplicateExtensionEvent, entry.nameNode,
                       message.View(), "Extension event names are unique for their target.",
                       "Choose another event name.");
            }

            continue;
        }

        // 같은 패키지의 앞선 선언, 또는 의존 패키지의 선언과 겹치면 이쪽이 S0814다.
        const uint32 package = c.modules_[entry.module].package;
        for (const uint32 other : extensionEvents_) {
            const Symbol& previous = c.symbols_[other];
            if (other == event || previous.owner != entry.owner || previous.name != entry.name) {
                continue;
            }

            const uint32 otherPackage = c.modules_[previous.module].package;
            const bool conflict = (otherPackage == package && DeclaredBefore(other, event)) ||
                                  (otherPackage != package && DependsOn(package, otherPackage));

            if (!conflict) {
                continue;
            }

            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("Extension event '{}.{}' is already declared in module '",
                                 c.symbols_[entry.owner].name, entry.name);
            AppendModuleDisplay(message, entry.module, previous.module);
            message.Append("'.");
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::DuplicateExtensionEvent, entry.nameNode,
                       message.View(),
                       "Extension event names are unique for their target in a package and its "
                       "dependencies.",
                       "Choose another event name.");
            }

            break;
        }
    }
}

void TypeChecker::CollectExtensionEvents() noexcept {
    const Compilation& c = compilation_;
    for (uint32 id = 0; id < c.symbols_.Size(); ++id) {
        const Symbol& entry = c.symbols_[id];
        if (entry.kind != SymbolKind::Event || entry.module >= c.modules_.Size() ||
            entry.node == NoNode ||
            c.trees_[entry.module].Node(entry.node).kind != SyntaxKind::ExtensionEvent) {
            continue;
        }

        if (auto pushed = extensionEvents_.TryPushBack(id); !pushed) {
            binder_.error_ = pushed.Error();
            return;
        }
    }
}

} // namespace rocks::sparks::detail
