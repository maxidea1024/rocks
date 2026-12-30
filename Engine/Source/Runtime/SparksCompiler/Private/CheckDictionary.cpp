#include "CompilationChecker.h"
#include "LanguageNames.h"
#include "TypeChecker.h"

#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/LiteralDictionary.h>

// 검증 리터럴의 사전 대조다(Docs/Design/ScriptRuntime 24장 28.2절 h-D3, 25장 29.34절 c5-D4 —
// S0433·S0434). 사전 절이
// 없는 종류는 대조하지 않는다(링크가 관문 — h-D1). 태그 redirect의 옛 이름은 진단 없이 받고 IR이
// 대상 이름을 쓴다.

namespace rocks::sparks::detail {

namespace {

// S0433이 제시하는 가까운 이름의 편집 거리 한도다(h-D3).
constexpr usize LiteralSuggestionDistance = 2;

struct LiteralKindText {
    StringView name; // 리터럴 이름(`Tag` 등)
    LiteralKind kind;
    StringView noun;       // 메시지의 종류 이름
    StringView missingFix; // 가까운 이름이 없을 때의 고치기
};

constexpr LiteralKindText LiteralKindTexts[] = {
    {"Tag", LiteralKind::Tag, "tag",
     "Add the tag to the engine and export the dictionary again, or use 'Tag.Find(text)' at run "
     "time."},
    {"Action", LiteralKind::Action, "input action",
     "Add the input action to the engine and export the dictionary again, or use "
     "'InputAction.Find(text)' at run time."},
    {"CVar", LiteralKind::CVar, "CVar",
     "Define it with '@cvar', or add it to the engine and export the dictionary again."},
};

} // namespace

LiteralValueType TypeChecker::LiteralValueTypeOf(uint32 type) const noexcept {
    return type == NoType        ? LiteralValueType::None
           : type == boolType_   ? LiteralValueType::Bool
           : type == intType_    ? LiteralValueType::Int
           : type == floatType_  ? LiteralValueType::Float
           : type == stringType_ ? LiteralValueType::String
                                 : LiteralValueType::None;
}

uint32 TypeChecker::CVarNameNode(uint32 module, uint32 declaration) const noexcept {
    const SyntaxTree& tree = compilation_.trees_[module];
    const uint32 attributes = tree.Child(declaration, 1);
    if (attributes == NoNode || tree.Node(attributes).kind != SyntaxKind::List) {
        return NoNode;
    }

    for (const uint32 attribute : tree.Children(attributes)) {
        if (tree.Node(attribute).kind != SyntaxKind::Attribute ||
            TokenText(module, attribute) != "cvar") {
            continue;
        }

        const uint32 list = tree.Child(attribute, 0);
        if (list == NoNode || tree.Node(list).kind != SyntaxKind::List ||
            tree.Children(list).IsEmpty()) {
            return NoNode;
        }

        const uint32 first = tree.Children(list)[0];
        const uint32 value = tree.Child(first, 1);
        return tree.Child(first, 0) == NoNode && value != NoNode &&
                       IsPlainStringLiteral(module, value)
                   ? value
                   : NoNode;
    }

    return NoNode;
}

bool TypeChecker::CollectScriptCVars() noexcept {
    if (scriptCVarsCollected_) {
        return true;
    }

    scriptCVarsCollected_ = true;
    Array<char> name(allocator_);
    // FieldType이 초기값을 검사하며 심볼을 더할 수 있어 번호로 훑고 값으로 복사한다.
    for (uint32 symbol = 0; symbol < compilation_.symbols_.Size(); ++symbol) {
        const Symbol entry = compilation_.symbols_[symbol];
        if (entry.kind != SymbolKind::Field || entry.module >= compilation_.trees_.Size() ||
            !HasAttribute(entry.module, entry.node, "cvar")) {
            continue;
        }

        const uint32 nameNode = CVarNameNode(entry.module, entry.node);
        const LiteralValueType type = LiteralValueTypeOf(FieldType(symbol));
        if (nameNode == NoNode || type == LiteralValueType::None) {
            continue; // `@cvar` 검사가 알린다
        }

        if (!DecodeLiteralText(entry.module, nameNode, name)) {
            return false;
        }

        Compilation::ScriptCVar cvar;
        cvar.offset = static_cast<uint32>(compilation_.scriptCVarText_.Size());
        cvar.length = static_cast<uint32>(name.Size());
        cvar.type = type;
        if (auto appended =
                compilation_.scriptCVarText_.TryAppend(Span<const char>(name.Data(), name.Size()));
            !appended) {
            binder_.error_ = appended.Error();
            return false;
        }

        if (auto pushed = compilation_.scriptCVars_.TryPushBack(cvar); !pushed) {
            binder_.error_ = pushed.Error();
            return false;
        }
    }

    return true;
}

LiteralValueType TypeChecker::ScriptCVarType(StringView name) const noexcept {
    for (usize at = 0; at < compilation_.ScriptCVarCount(); ++at) {
        const Compilation::ScriptCVarInfo cvar = compilation_.ScriptCVarAt(at);
        if (cvar.name == name) {
            return cvar.type;
        }
    }

    return LiteralValueType::None;
}

void TypeChecker::CheckDictionaryLiteral(const CheckContext& context, uint32 nameNode,
                                         StringView literal, uint32 type) noexcept {
    const LiteralKindText* text = nullptr;
    for (const LiteralKindText& candidate : LiteralKindTexts) {
        if (candidate.name == literal) {
            text = &candidate;
        }
    }

    if (literal == "Asset") {
        CheckAssetLiteral(context, nameNode, type);
        return;
    }

    if (text == nullptr) {
        return; // Row는 Row 사전 단계(SE-A5)
    }

    Array<char> decoded(allocator_);
    if (!DecodeLiteralText(context.module, nameNode, decoded)) {
        return; // 할당 실패(binder_.error_)
    }

    const StringView name(decoded.Data(), decoded.Size());
    const LiteralDictionary* dictionary = compilation_.DictionaryFor(text->kind);
    LiteralValueType holds = LiteralValueType::None;
    if (text->kind == LiteralKind::CVar) {
        // 같은 컴파일의 `@cvar`가 먼저다(사전 절이 없어도 대조한다).
        if (!CollectScriptCVars()) {
            return;
        }

        holds = ScriptCVarType(name);
        if (holds == LiteralValueType::None && dictionary != nullptr) {
            holds = dictionary->CVarType(name);
        }

        if (holds == LiteralValueType::None && dictionary == nullptr) {
            return;
        }
    } else if (dictionary == nullptr || dictionary->Contains(text->kind, name)) {
        return;
    }

    if (text->kind == LiteralKind::Tag) {
        const StringView target = dictionary->RedirectOf(name);
        if (!target.IsEmpty()) {
            RecordLiteralRedirect(context.module, nameNode, target);
            return;
        }
    }

    if (holds == LiteralValueType::None) {
        const StringView nearest = dictionary->Nearest(text->kind, name, LiteralSuggestionDistance);
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("Unknown {} '{}'.", text->noun, name);
        StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
        if (nearest.IsEmpty()) {
            fix.Append(text->missingFix);
        } else {
            fix.AppendFormat("Write '{}'.", nearest);
        }

        if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
            Report(context, DiagnosticCode::UnknownLiteralName, nameNode, message.View(),
                   "The engine's literal dictionary does not list this name.", fix.View());
        }

        return;
    }

    // CVar: 기대 `CVarRef<T>`의 T가 변수의 타입이어야 한다(링크 d-D5와 같은 뜻).
    const uint32 wanted = Argument(type, 0);
    if (wanted == NoType || LiteralValueTypeOf(wanted) == holds) {
        return;
    }

    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    message.AppendFormat("CVar '{}' holds {}, not ", name, LiteralValueTypeName(holds));
    AppendDisplayType(message, wanted);
    message.Append(".");
    StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
    fix.AppendFormat("Use 'CVarRef<{}>'.", LiteralValueTypeName(holds));
    if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
        Report(context, DiagnosticCode::LiteralTypeMismatch, nameNode, message.View(),
               "The expected 'CVarRef<T>' gives the value type, and the CVar holds another one.",
               fix.View());
    }
}

void TypeChecker::CheckAssetLiteral(const CheckContext& context, uint32 nameNode,
                                    uint32 type) noexcept {
    const LiteralDictionary* dictionary = compilation_.DictionaryFor(LiteralKind::Asset);
    if (dictionary == nullptr) {
        return;
    }

    Array<char> decoded(allocator_);
    if (!DecodeLiteralText(context.module, nameNode, decoded)) {
        return; // 할당 실패(binder_.error_)
    }

    const StringView path(decoded.Data(), decoded.Size());
    usize index = 0;
    auto found = dictionary->FindAsset(path, index);
    if (!found) {
        binder_.error_ = found.Error();
        return;
    }

    if (!found.Value()) {
        const StringView nearest =
            dictionary->Nearest(LiteralKind::Asset, path, LiteralSuggestionDistance);
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("Unknown asset '{}'.", path);
        StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
        if (nearest.IsEmpty()) {
            fix.Append("Cook the asset and export the dictionary again, or use "
                       "'Assets.Find<T>(path)' at run time.");
        } else {
            fix.AppendFormat("Write '{}'.", nearest);
        }

        if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
            Report(context, DiagnosticCode::UnknownLiteralName, nameNode, message.View(),
                   "The engine's literal dictionary does not list this asset path.", fix.View());
        }

        return;
    }

    // 기대 에셋 타입: 하드 `T`는 그대로, `Soft<T>`는 T다.
    const uint32 wanted = IsLanguage(type, "Soft") ? Argument(type, 0) : type;
    if (wanted == NoType || wanted == UnresolvedType) {
        return;
    }

    // 사전의 대표 타입이 기대 타입의 파생이어야 한다(binding schema base 사슬 — 언어 서버 후보와
    // 같은 TypeFacts::AssetFits). schema에 없는 이름(노출되지 않은 타입)은 파생이 아니다.
    const StringView typeName = dictionary->AssetTypeAt(index);
    uint32 symbol = binder_.FindName(SpaceKey(NameSpaceKind::Engine, 0), typeName);
    if (symbol == AmbiguousSymbol ||
        (symbol != NoSymbol && compilation_.symbols_[symbol].kind != SymbolKind::EngineType)) {
        symbol = NoSymbol;
    }

    if (TypeFacts(compilation_).AssetFits(symbol, type)) {
        return;
    }

    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    message.AppendFormat("Asset '{}' has type '{}', not '", path, typeName);
    AppendDisplayType(message, wanted);
    message.Append("'.");
    StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
    fix.Append("Use the path of an asset of type '");
    AppendDisplayType(fix, wanted);
    fix.Append("', or change the expected type.");
    if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
        Report(context, DiagnosticCode::LiteralTypeMismatch, nameNode, message.View(),
               "The expected type gives the asset type, and the asset at this path is of another "
               "type.",
               fix.View());
    }
}

void TypeChecker::CheckCVarAgainstDictionary(const CheckContext& context, uint32 nameNode,
                                             uint32 fieldType) noexcept {
    const LiteralDictionary* dictionary = compilation_.DictionaryFor(LiteralKind::CVar);
    const LiteralValueType own = LiteralValueTypeOf(fieldType);
    if (dictionary == nullptr || own == LiteralValueType::None) {
        return;
    }

    Array<char> decoded(allocator_);
    if (!DecodeLiteralText(context.module, nameNode, decoded)) {
        return;
    }

    const StringView name(decoded.Data(), decoded.Size());
    const LiteralValueType engine = dictionary->CVarType(name);
    if (engine == LiteralValueType::None || engine == own) {
        return;
    }

    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
    message.AppendFormat("CVar '{}' holds {} in the engine, not {}.", name,
                         LiteralValueTypeName(engine), LiteralValueTypeName(own));
    StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
    fix.AppendFormat("Use another name, or make the field a '{}'.", LiteralValueTypeName(engine));
    if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
        Report(context, DiagnosticCode::LiteralTypeMismatch, nameNode, message.View(),
               "A '@cvar' field registers into the CVar of that name, so the types must match.",
               fix.View());
    }
}

void TypeChecker::RecordLiteralRedirect(uint32 module, uint32 node, StringView target) noexcept {
    Compilation& c = compilation_;
    for (const Compilation::LiteralRedirect& entry : c.literalRedirects_) {
        if (entry.module == module && entry.node == node) {
            return; // 같은 식을 다시 검사했다
        }
    }

    if (auto pushed =
            c.literalRedirects_.TryPushBack(Compilation::LiteralRedirect{module, node, target});
        !pushed) {
        binder_.error_ = pushed.Error();
    }
}

} // namespace rocks::sparks::detail

namespace rocks::sparks {

bool Compilation::LiteralCallKind(uint32 module, uint32 call, LiteralKind& kind) const noexcept {
    if (module >= trees_.Size() || call >= trees_[module].NodeCount() ||
        trees_[module].Node(call).kind != SyntaxKind::Call) {
        return false;
    }

    const uint32 symbol = NodeSymbol(module, trees_[module].Child(call, 0));
    if (symbol == NoSymbol) {
        return false;
    }

    // `Tag`은 타입 리터럴(prelude 타입), `Action`·`CVar`는 prelude 리터럴 값이다(CheckCalls).
    const Symbol& entry = symbols_[symbol];
    const bool literal =
        (entry.kind == SymbolKind::PreludeType &&
         detail::LanguageNames()[entry.index].kind == detail::LanguageNameKind::TypeLiteral) ||
        (entry.kind == SymbolKind::PreludeValue &&
         detail::LanguageNames()[entry.index].kind == detail::LanguageNameKind::Literal);
    if (!literal) {
        return false;
    }

    for (const detail::LiteralKindText& candidate : detail::LiteralKindTexts) {
        if (candidate.name == entry.name) {
            kind = candidate.kind;
            return true;
        }
    }

    // `Asset`은 경로 사전이다(29.34절 c5-D6 — 대조 문구 표 LiteralKindTexts 밖).
    if (entry.name == "Asset") {
        kind = LiteralKind::Asset;
        return true;
    }

    return false; // Row·Loc
}

bool Compilation::AssetTypeFits(uint32 expected, StringView typeName) const noexcept {
    if (expected == NoType) {
        return true;
    }

    if (expected >= types_.Size()) {
        return false;
    }

    uint32 asset = NoSymbol;
    for (uint32 symbol = 0; symbol < symbols_.Size() && asset == NoSymbol; ++symbol) {
        if (symbols_[symbol].kind == SymbolKind::EngineType && symbols_[symbol].name == typeName) {
            asset = symbol;
        }
    }

    return detail::TypeFacts(*this).AssetFits(asset, expected);
}

} // namespace rocks::sparks
