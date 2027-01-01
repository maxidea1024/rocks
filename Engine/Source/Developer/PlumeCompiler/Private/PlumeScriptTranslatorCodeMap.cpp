#include "PlumeScriptTranslator.h"
#include "PlumeCompileMessageRules.h"
#include "PlumeSystemCollections.h"
#include "PlumeTranslatorNames.h"

#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeEngineConstants.h>

// Plume 코드 노드의 맵 이름 읽기·쓰기다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4c1·PU4d4c2). 점 이름 사슬을 맵 이름으로 풀고, 타입 근원에서
// 타입을 정해 6.12.4절 읽기 규칙으로 읽는다. 모은 표(PlumeFrontGatheredTable.h)가 타입·기본값을
// 낮추는 차례에서 떼어 낸다.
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
    FrontCodeMapName name;
    if (!CodeMapResolve(context, at, text, name)) {
        return true;
    }

    if (!name.type.IsValid()) {
        CodeMapNoteUnknown(name.name);
        return false;
    }

    const FrontCodeType codeType = CodeTypeOfPin(name.type);
    if (!codeType.IsValid()) {
        CodeReportSubject(context, PlumeCompileMessageCode::UnsupportedType, CodeStartOf(at), text);
        return true;
    }

    // 읽기 규칙의 메시지(그래프 노드 꼴)에도 코드 위치를 붙인다.
    const usize firstMessage = messages_.Size();
    const uint32 value = CodeMapReadValue(context, name);
    CodeMapPlaceMessages(context, firstMessage, at.line, at.column);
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

bool PlumeScriptTranslator::CodeMapResolve(FrontCodeContext& context, const PlumeCodeNode& at,
                                           StringView text, FrontCodeMapName& out) noexcept {
    out = FrontCodeMapName{};
    auto interned = request_.registry.Names().TryIntern(text);
    if (!interned) {
        outOfMemory_ = outOfMemory_ || interned.Error() == ErrorCode::OutOfMemory;
        CodeReportSubject(context, PlumeCompileMessageCode::InternalError, CodeStartOf(at), text);
        return false;
    }

    // 별칭 메시지(그래프 노드 꼴)에도 코드 위치를 붙인다.
    const usize firstMessage = messages_.Size();
    out.original = interned.Value();
    // 생성자는 pool에 있는 이름만 찾는다. 코드 원문이 남김 mask 이름을 처음 들였으면 여기서 정한다
    // (모으기 번역과 마지막 번역이 같은 이름을 보아야 한다).
    if (dataInstanceAlive_.IsNone() && text == TranslatorDataInstanceAlive) {
        dataInstanceAlive_ = out.original;
    }

    out.name = AliasName(context.graphNode, out.original, context.node, Name());
    if (out.name.IsNone()) {
        CodeMapPlaceMessages(context, firstMessage, at.line, at.column);
        context.failed = true;
        return false;
    }

    NameLease lease;
    const StringView aliased = NameText(out.name, lease);
    if (InstanceReadsParticles(aliased, context.node, Name())) {
        CodeMapPlaceMessages(context, firstMessage, at.line, at.column);
        context.failed = true;
        return false;
    }

    // 컴파일 상수는 그 상수 타입이다(모은 표·사슬보다 먼저 — 06.12.11 PU4e1).
    const PlumeTypeId constantType = CompileConstantType(context.graphNode, text, false);
    if (constantType.IsValid()) {
        out.type = constantType;
        out.isStatic = false;
        NoteCodeTouch(context.graphNode, out);
        return true;
    }

    bool erroneous = false;
    out.type = CodeMapKnownType(context, out.name, aliased, out.isStatic, erroneous);
    if (erroneous) {
        CodeMapPlaceMessages(context, firstMessage, at.line, at.column);
        context.failed = true;
        return false;
    }

    // 맵 히스토리 걷기의 코드 낱말 등록이다(모으기 번역 — 06.12.17 PU4f2d1b).
    NoteCodeTouch(context.graphNode, out);
    return true;
}

void PlumeScriptTranslator::CodeMapNoteUnknown(Name name) noexcept {
    // 모으기 번역은 모른 이름을 남긴다(모은 표에 생기면 모으기를 다시 한다).
    if (!collect_) {
        return;
    }

    for (const Name unknown : codeUnknownNames_) {
        if (unknown == name) {
            return;
        }
    }

    if (!codeUnknownNames_.TryPushBack(name)) {
        outOfMemory_ = true;
    }
}

uint32 PlumeScriptTranslator::CodeMapReadValue(FrontCodeContext& context,
                                               const FrontCodeMapName& name) noexcept {
    codeRead_ = true;
    const uint32 value = CodeMapReadRule(context, name);
    codeRead_ = false;
    return value;
}

uint32 PlumeScriptTranslator::CodeMapReadRule(FrontCodeContext& context,
                                              const FrontCodeMapName& name) noexcept {
    // 기본값은 모은 표의 처음 기록이다(MapGet·Input 노드와 같은 값 — 낮추는 차례에 매이지 않는다).
    const FrontGatheredRead* gathered = gathered_.Find(name.name);
    const bool sameType = gathered != nullptr && gathered->type == name.type;
    const Span<const uint8> stored =
        sameType ? gathered_.DefaultBytes(*gathered) : Span<const uint8>();
    // 컴파일 상수는 MapGet처럼 먼저다(별칭 전 이름 — 06.12.11 PU4e1).
    uint32 constant = FrontNone;
    if (ReadCompileConstant(context.graphNode, name.original,
                            PlumePinTypeRef{name.type, name.isStatic}, context.node, Name(), true,
                            constant)) {
        return constant;
    }

    // 즉시 상수 후보는 MapGet과 같다(별칭 전 Module., 호출 깊이 ≤ 1 — 6.12.7절).
    const bool candidate = IsModuleInputName(name.original) && DepthOf(context.graphNode) <= 1;
    if (name.isStatic) {
        NameLease lease;
        StringBuilder<> rapid(allocator_);
        if (candidate && !RapidName(context.graphNode, NameText(name.name, lease), rapid)) {
            outOfMemory_ = true;
            return ErrorValue();
        }

        const uint32 fallback = MakeStatic(name.type, sameType ? gathered->staticFallback : 0);
        return ReadStaticParameter(context.graphNode, name.name, name.type, context.mapHead,
                                   fallback, rapid.View(), context.node, Name());
    }

    if (candidate && IsRapidIterationType(name.type)) {
        return ReadRapidParameter(context.graphNode, name.name, name.type, context.mapHead, stored,
                                  context.node, Name());
    }

    uint32 defaultValue = FrontNone;
    if (!stored.IsEmpty()) {
        defaultValue = BytesValue(PlumePinTypeRef{name.type, false}, stored, context.node, Name());
    }

    return ReadParameter(name.name, name.type, context.mapHead, defaultValue, context.node, Name());
}

bool PlumeScriptTranslator::CodeMapTarget(FrontCodeContext& context, Span<const uint32> chain,
                                          const PlumeCodeNode& root, const FrontCodeValue* assigned,
                                          FrontCodeTarget& out) noexcept {
    // 이름 부분은 뿌리 바로 위 Member 고리들이다(첫 index부터 바깥은 성분 고르기).
    usize members = 0;
    while (members < chain.Size() &&
           CodeNode(context, chain[chain.Size() - 1 - members]).kind == PlumeCodeNodeKind::Member) {
        ++members;
    }

    const bool pinRoot = (!context.mapInputPin.IsEmpty() && root.text == context.mapInputPin) ||
                         (!context.mapOutputPin.IsEmpty() && root.text == context.mapOutputPin);
    StringBuilder<> path(allocator_);
    bool appended = pinRoot || path.TryAppend(root.text);
    for (usize step = 0; step < members && appended; ++step) {
        const PlumeCodeNode& member = CodeNode(context, chain[chain.Size() - 1 - step]);
        appended = (path.View().IsEmpty() || path.TryAppend(CodeMapSeparator)) &&
                   path.TryAppend(member.text);
    }

    if (!appended) {
        outOfMemory_ = true;
        return false;
    }

    const PlumeCodeNode at = CodeStartOf(root);
    // 쓴 값이 나갈 맵 출력 핀이 없다(쓰기가 사라진다).
    if (context.mapOutputPin.IsEmpty()) {
        CodeReportSubject(context, PlumeCompileMessageCode::CodeMapWriteWithoutOutput, at,
                          path.View());
        return false;
    }

    // 맵 입력·대입 값이 오류면 그 결함은 이미 알렸다.
    if (context.mapFailed || (assigned != nullptr && assigned->IsError())) {
        context.failed = true;
        return false;
    }

    // 가장 긴 알려진 앞부분 이름을 찾는다(읽기와 같다 — 뗀 마디는 성분 고르기).
    usize stripped = 0;
    usize length = path.View().ByteCount();
    StringView tried;
    FrontCodeMapName name;
    while (true) {
        tried = StringView(path.View().Data(), length);
        if (!CodeMapResolve(context, at, tried, name)) {
            return false;
        }

        if (name.type.IsValid()) {
            break;
        }

        const usize segments = members + (pinRoot ? 0 : 1) - stripped;
        const usize outer = chain.Size() - members + stripped;
        if (segments <= CodeMapMinSegments ||
            !CodeMapIsSwizzleWord(CodeNode(context, chain[outer]).text)) {
            break;
        }

        length -= CodeNode(context, chain[outer]).text.ByteCount() + CodeMapSeparator.ByteCount();
        ++stripped;
    }

    // 모르는 이름은 쓸 수 없다(코드는 새 이름을 만들지 않는다 — UE와 같다). 그래프가 타입을
    // 알려 주면 모으기 반복이 다시 번역한다.
    if (!name.type.IsValid()) {
        CodeMapNoteUnknown(name.name);
        CodeReportSubject(context, PlumeCompileMessageCode::CodeUnknownParameterType, at, tried);
        return false;
    }

    // 성분 고르기는 뗀 마디와 바깥 고리다.
    const usize limit = chain.Size() - members + stripped;
    const StringView subject = tried;
    // 코드 값은 리터럴이어도 static 값이 아니다(static 전파는 그래프만).
    if (name.isStatic) {
        CodeReportSubject(context, PlumeCompileMessageCode::StaticNotResolved, at, subject);
        return false;
    }

    const FrontCodeType codeType = CodeTypeOfPin(name.type);
    if (!codeType.IsValid()) {
        CodeReportSubject(context, PlumeCompileMessageCode::UnsupportedType, at, subject);
        return false;
    }

    out.map = true;
    out.mapName = name.name;
    out.mapType = name.type;
    out.mapOriginal = name.original;
    out.type = codeType;
    out.line = at.line;
    out.column = at.column;
    for (uint32 index = 0; index < codeType.Count(); ++index) {
        out.components[index] = static_cast<uint8>(index);
    }

    if (assigned != nullptr && limit == 0) {
        out.mapCurrent = CodeZero(codeType);
    } else {
        const usize firstMessage = messages_.Size();
        const uint32 value = CodeMapReadValue(context, name);
        CodeMapPlaceMessages(context, firstMessage, at.line, at.column);
        const Span<const PlumeIrValue> components = Components(value);
        if (values_[value].IsError() || outOfMemory_ || components.Size() != codeType.Count()) {
            if (!values_[value].IsError() && !outOfMemory_) {
                CodeReportSubject(context, PlumeCompileMessageCode::InternalError, at, subject);
            }

            context.failed = true;
            return false;
        }

        out.mapCurrent = CodeMake(codeType, components);
    }

    return CodeTargetSelect(context, chain, limit, out);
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
    }

    // 데이터셋 이름(입자 단계 Particles., 시스템·이미터 단계 인스턴스 이름 — PU4e1).
    // 다듬기가 버린 속성도 같은 근원이다(읽기 값은 읽기 규칙 — 갱신은 타입 0 값).
    if (IsDataSetName(text)) {
        if (const FrontAttribute* attribute = FindAttribute(name)) {
            return attribute->type;
        }

        if (const PlumeScriptAttribute* discarded = FindDiscarded(name)) {
            return discarded->type;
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

    // 6. 엔진 상수 표(별칭 뒤 Engine.<이름>.X는 표 이름 Engine.Emitter.X — PU4e1).
    const PlumeEngineConstant* engineConstant = FindPlumeEngineConstant(text);
    StringBuilder<> tableName(allocator_);
    if (engineConstant == nullptr && EngineTableName(text, tableName)) {
        engineConstant = FindPlumeEngineConstant(tableName.View());
    }

    if (const PlumeEngineConstant* constant = engineConstant) {
        auto type = PlumeEngineConstantType(*constant);
        if (!type) {
            outOfMemory_ = outOfMemory_ || type.Error() == ErrorCode::OutOfMemory;
            erroneous = true;
            return PlumeTypeId();
        }

        return type.Value();
    }

    // 7. 매개변수 컬렉션 선언(Docs/Design/Plume/12-GameplayIntegration/
    // 12.11-Pu11a1CollectionCompile.ko.md 12.11.5절 PUD531 — UE HandleExternalVariableRead →
    // FindMatchingCollection). 찾지 못하면 타입 없음이고, 컬렉션 메시지는 그 이름의 uniform 결합이
    // 낸다.
    if (detail::IsPlumeCollectionName(text)) {
        auto found =
            detail::LookupPlumeCollection(request_.collections, request_.registry.Names(), text);
        if (!found) {
            outOfMemory_ = outOfMemory_ || found.Error() == ErrorCode::OutOfMemory;
            erroneous = true;
            return PlumeTypeId();
        }

        if (found.Value().status == detail::PlumeCollectionLookupStatus::Found) {
            isStatic = false;
            return found.Value().parameter->type;
        }
    }

    return PlumeTypeId();
}

void PlumeScriptTranslator::CodeMapPlaceMessages(const FrontCodeContext& context, usize first,
                                                 uint32 line, uint32 column) noexcept {
    // first 뒤 이 노드의 위치 없는 메시지는 호출자가 방금 부른 별칭·읽기·쓰기 규칙의 것뿐이다
    // (노드 핀 메시지는 코드 실행 전에 나고, 코드 메시지는 늘 위치가 있다).
    // 자리를 붙인 뒤 앞에 같은 메시지가 있으면 버린다(ReportAt과 같은 규칙 — for 반복이 같은
    // 자리 메시지를 늘리지 않는다, PU4d4d).
    usize index = first;
    while (index < messages_.Size()) {
        PlumeCompileMessage& message = messages_[index];
        if (message.node != context.node || message.line != 0) {
            ++index;
            continue;
        }

        message.line = line;
        message.column = column;
        bool repeated = false;
        for (usize earlier = 0; earlier < index && !repeated; ++earlier) {
            repeated = detail::PlumeSameCompileMessage(messages_[earlier], message);
        }

        if (!repeated || !messages_.TryRemoveAt(index).IsOk()) {
            ++index;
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
