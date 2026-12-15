#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeEngineConstants.h>

// Plume 코드 노드의 맵 이름 읽기다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4c1). 점 이름 사슬을 맵 이름으로 풀고, 타입 근원에서 타입을
// 정해 6.12.4절 읽기 규칙으로 읽는다. 모은 표(PlumeFrontGatheredTable.h)가 타입·기본값을 낮추는
// 차례에서 떼어 낸다.
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView CodeMapParticlesPrefix = "Particles.";
constexpr StringView CodeMapSeparator = ".";
constexpr StringView CodeMapSwizzlePosition = "xyzw";
constexpr StringView CodeMapSwizzleColor = "rgba";
// swizzle 꼴 끝 마디의 글자 수 상한이다(벡터 성분 수).
constexpr usize CodeMapMaxSwizzle = 4;
// swizzle 마디를 떼고 남는 앞부분 이름의 최소 마디 수다.
constexpr usize CodeMapMinSegments = 2;

// 낱말이 swizzle 꼴(xyzw 또는 rgba 글자 1–4개)인가. 두 무리를 섞은 꼴도 꼴로 본다(섞임은
// swizzle 낮추기가 CodeSyntax로 알린다).
bool CodeMapIsSwizzleWord(StringView word) noexcept {
    if (word.IsEmpty() || word.ByteCount() > CodeMapMaxSwizzle) {
        return false;
    }

    for (usize index = 0; index < word.ByteCount(); ++index) {
        bool letter = false;
        for (usize set = 0; set < CodeMapSwizzlePosition.ByteCount(); ++set) {
            letter = letter || word.Data()[index] == CodeMapSwizzlePosition.Data()[set] ||
                     word.Data()[index] == CodeMapSwizzleColor.Data()[set];
        }

        if (!letter) {
            return false;
        }
    }

    return true;
}

} // namespace

bool PlumeScriptTranslator::CodeIsMapPath(const FrontCodeContext& context,
                                          uint32 index) const noexcept {
    if (!context.hasMap || CodeNode(context, index).kind != PlumeCodeNodeKind::Member) {
        return false;
    }

    uint32 current = index;
    while (CodeNode(context, current).kind == PlumeCodeNodeKind::Member) {
        current = CodeChild(context, current, 0);
    }

    // 뿌리가 지역 변수·값 핀이면 swizzle·멤버 사슬이다.
    const PlumeCodeNode& root = CodeNode(context, current);
    return root.kind == PlumeCodeNodeKind::Name && CodeFindVariable(root.text) < 0;
}

FrontCodeValue PlumeScriptTranslator::CodeMapRead(FrontCodeContext& context,
                                                  uint32 index) noexcept {
    // 사슬을 바깥부터 모은다(members[0]이 끝 마디).
    Array<uint32> members(allocator_);
    uint32 current = index;
    while (CodeNode(context, current).kind == PlumeCodeNodeKind::Member) {
        if (!members.TryPushBack(current)) {
            outOfMemory_ = true;
            return FrontCodeValue{};
        }

        current = CodeChild(context, current, 0);
    }

    const PlumeCodeNode& root = CodeNode(context, current);
    // 뿌리가 맵 핀 이름이면 경로는 그 뒤 마디들이다(M.Particles.Age → Particles.Age).
    const bool pinRoot = (!context.mapInputPin.IsEmpty() && root.text == context.mapInputPin) ||
                         (!context.mapOutputPin.IsEmpty() && root.text == context.mapOutputPin);
    StringBuilder<> path(allocator_);
    bool appended = pinRoot || path.TryAppend(root.text);
    for (usize step = members.Size(); step > 0 && appended; --step) {
        const PlumeCodeNode& member = CodeNode(context, members[step - 1]);
        appended = (path.View().IsEmpty() || path.TryAppend(CodeMapSeparator)) &&
                   path.TryAppend(member.text);
    }

    if (!appended) {
        outOfMemory_ = true;
        return FrontCodeValue{};
    }

    // 맵 입력이 오류면 그 결함은 이미 알렸다.
    if (context.mapFailed) {
        context.failed = true;
        return FrontCodeValue{};
    }

    // 가장 긴 알려진 앞부분 이름을 찾는다(UE SearchArrayForPartialNameMatch). 떼는 끝 마디는
    // swizzle 꼴이어야 하고(Plume 코드 타입에 struct 멤버는 없다), 남은 마디는 안쪽부터 차례로
    // swizzle한다(Particles.Color.rgb.x).
    usize stripped = 0;
    usize length = path.View().ByteCount();
    while (true) {
        FrontCodeValue value;
        const StringView prefix(path.View().Data(), length);
        if (CodeMapReadPath(context, root, prefix, value)) {
            for (usize step = stripped; step > 0 && !value.IsError(); --step) {
                value = CodeSwizzle(context, CodeNode(context, members[step - 1]), value);
            }

            return value;
        }

        // 앞부분 이름은 두 마디 이상이다(맵 이름은 이름공간이 있다).
        const usize segments = members.Size() + (pinRoot ? 0 : 1) - stripped;
        const bool more = segments > CodeMapMinSegments &&
                          CodeMapIsSwizzleWord(CodeNode(context, members[stripped]).text);
        if (!more) {
            CodeReportSubject(context, PlumeCompileMessageCode::CodeUnknownParameterType,
                              CodeStartOf(root), prefix);
            return FrontCodeValue{};
        }

        length -=
            CodeNode(context, members[stripped]).text.ByteCount() + CodeMapSeparator.ByteCount();
        ++stripped;
    }
}

bool PlumeScriptTranslator::CodeMapReadPath(FrontCodeContext& context, const PlumeCodeNode& at,
                                            StringView text, FrontCodeValue& out) noexcept {
    out = FrontCodeValue{};
    auto interned = request_.registry.Names().TryIntern(text);
    if (!interned) {
        outOfMemory_ = outOfMemory_ || interned.Error() == ErrorCode::OutOfMemory;
        CodeReportSubject(context, PlumeCompileMessageCode::InternalError, CodeStartOf(at), text);
        return true;
    }

    // 별칭·읽기 규칙의 메시지(그래프 노드 꼴)에도 코드 위치를 붙인다.
    const usize firstMessage = messages_.Size();
    const Name original = interned.Value();
    // 생성자는 pool에 있는 이름만 찾는다. 코드 원문이 남김 mask 이름을 처음 들였으면 여기서 정한다
    // (모으기 번역과 마지막 번역이 같은 이름을 보아야 한다).
    if (dataInstanceAlive_.IsNone() && text == TranslatorDataInstanceAlive) {
        dataInstanceAlive_ = original;
    }

    const Name name = AliasName(context.graphNode, original, context.node, Name());
    if (name.IsNone()) {
        CodeMapPlaceMessages(context, firstMessage, at);
        context.failed = true;
        return true;
    }

    NameLease lease;
    const StringView aliased = NameText(name, lease);
    bool isStatic = false;
    bool erroneous = false;
    const PlumeTypeId type = CodeMapKnownType(context, name, aliased, isStatic, erroneous);
    if (erroneous) {
        CodeMapPlaceMessages(context, firstMessage, at);
        context.failed = true;
        return true;
    }

    if (!type.IsValid()) {
        // 모으기 번역은 모른 이름을 남긴다(모은 표에 생기면 모으기를 다시 한다).
        bool known = false;
        for (const Name unknown : codeUnknownNames_) {
            known = known || unknown == name;
        }

        if (collect_ && !known && !codeUnknownNames_.TryPushBack(name)) {
            outOfMemory_ = true;
        }

        return false;
    }

    const FrontCodeType codeType = CodeTypeOfPin(type);
    if (!codeType.IsValid()) {
        CodeReportSubject(context, PlumeCompileMessageCode::UnsupportedType, CodeStartOf(at), text);
        return true;
    }

    const uint32 value = CodeMapReadValue(context, name, original, type, isStatic);
    CodeMapPlaceMessages(context, firstMessage, at);
    const Span<const PlumeIrValue> components = Components(value);
    if (values_[value].IsError() || outOfMemory_ || components.Size() != codeType.Count()) {
        // 읽기 규칙이 알렸다(성분 수 어긋남은 핀 타입 대응 결함이다).
        if (!values_[value].IsError() && !outOfMemory_) {
            CodeReportSubject(context, PlumeCompileMessageCode::InternalError, CodeStartOf(at),
                              text);
        }

        context.failed = true;
        return true;
    }

    out = CodeMake(codeType, components);
    return true;
}

uint32 PlumeScriptTranslator::CodeMapReadValue(FrontCodeContext& context, Name name, Name original,
                                               PlumeTypeId type, bool isStatic) noexcept {
    // 기본값은 모은 표의 처음 기록이다(MapGet·Input 노드와 같은 값 — 낮추는 차례에 매이지 않는다).
    const FrontGatheredRead* gathered = gathered_.Find(name);
    const bool sameType = gathered != nullptr && gathered->type == type;
    const Span<const uint8> stored =
        sameType ? gathered_.DefaultBytes(*gathered) : Span<const uint8>();
    // 즉시 상수 후보는 MapGet과 같다(별칭 전 Module., 호출 깊이 ≤ 1 — 6.12.7절).
    const bool candidate = IsModuleInputName(original) && DepthOf(context.graphNode) <= 1;
    if (isStatic) {
        NameLease lease;
        StringBuilder<> rapid(allocator_);
        if (candidate && !RapidName(NameText(name, lease), rapid)) {
            outOfMemory_ = true;
            return ErrorValue();
        }

        const uint32 fallback = MakeStatic(type, sameType ? gathered->staticFallback : 0);
        return ReadStaticParameter(context.graphNode, name, type, context.mapHead, fallback,
                                   rapid.View(), context.node, Name());
    }

    if (candidate && IsRapidIterationType(type)) {
        return ReadRapidParameter(name, type, context.mapHead, stored, context.node, Name());
    }

    uint32 defaultValue = FrontNone;
    if (!stored.IsEmpty()) {
        defaultValue = BytesValue(PlumePinTypeRef{type, false}, stored, context.node, Name());
    }

    return ReadParameter(name, type, context.mapHead, defaultValue, context.node, Name());
}

PlumeTypeId PlumeScriptTranslator::CodeMapKnownType(FrontCodeContext& context, Name name,
                                                    StringView text, bool& isStatic,
                                                    bool& erroneous) noexcept {
    // 1. 사슬의 쓰기·떨어진 값 기록.
    uint32 written = FrontNone;
    if (LatestWrite(context.mapHead, name, written) || FindImplicit(name, written)) {
        const FrontValue& value = values_[written];
        erroneous = value.IsError();
        isStatic = value.isStatic;
        return value.type;
    }

    // 2. 수식 이름은 원본의 알려진 타입, 3. 속성 layout.
    if (text.StartsWith(CodeMapParticlesPrefix, StringComparison::CaseSensitive)) {
        Name source;
        const FrontModifier modifier = ModifierOf(text, source, context.node, Name());
        if (modifier != FrontModifier::None) {
            if (source.IsNone()) {
                erroneous = true;
                return PlumeTypeId();
            }

            NameLease lease;
            return ModifierSourceType(source, NameText(source, lease), context.mapHead);
        }

        if (const FrontAttribute* attribute = FindAttribute(name)) {
            return attribute->type;
        }
    }

    // 4. 모은 표(MapGet 읽기·MapSet 쓰기·Input 노드 — 모으기 번역이 넘긴다).
    if (const FrontGatheredRead* read = gathered_.Find(name)) {
        isStatic = read->isStatic;
        return read->type;
    }

    // 5. 남김 mask(읽기 규칙의 특수 이름).
    if (name == dataInstanceAlive_) {
        return PlumeTypes::Bool;
    }

    // 6. 엔진 상수 표.
    if (const PlumeEngineConstant* constant = FindPlumeEngineConstant(text)) {
        auto type = PlumeEngineConstantType(*constant);
        if (!type) {
            outOfMemory_ = outOfMemory_ || type.Error() == ErrorCode::OutOfMemory;
            erroneous = true;
            return PlumeTypeId();
        }

        return type.Value();
    }

    return PlumeTypeId();
}

void PlumeScriptTranslator::CodeMapPlaceMessages(const FrontCodeContext& context, usize first,
                                                 const PlumeCodeNode& at) noexcept {
    for (usize index = first; index < messages_.Size(); ++index) {
        if (messages_[index].node == context.node && messages_[index].line == 0) {
            messages_[index].line = at.line;
            messages_[index].column = at.column;
        }
    }
}

bool PlumeScriptTranslator::NoteGathered(Name name, PlumePinTypeRef type,
                                         Span<const uint8> defaultBytes,
                                         int32 staticFallback) noexcept {
    FrontGatheredRead read;
    read.name = name;
    read.type = type.type;
    read.isStatic = type.isStatic;
    read.staticFallback = staticFallback;
    if (!gathered_.Note(read, defaultBytes)) {
        outOfMemory_ = true;
        return false;
    }

    return true;
}

bool PlumeScriptTranslator::SetGathered(const FrontGatheredTable& gathered) noexcept {
    return gathered_.CopyFrom(gathered);
}

} // namespace rocks::plume_compiler_detail
