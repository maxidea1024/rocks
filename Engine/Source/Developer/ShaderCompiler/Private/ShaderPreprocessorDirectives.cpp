#include "ShaderPreprocessorRun.h"

#include <Platform/Memory.h>

// 전처리 진행이다: include 폐포, 지시문, 조건 상태. 파일은 나눈 원문(ShaderLexedSource.h)으로 읽고
// 출력은 OutputWriter가 쓴다. 규칙은 공개 헤더 ShaderPreprocessor.h 주석을 따른다.
namespace rocks::shader {

namespace preprocess_detail {

namespace preprocess_driver_detail {

constexpr StringView EntryExtension(".rsf");

// 읽은 원문 파일 하나다. source는 캐시를 빌린다.
struct SourceFile {
    const CachedSource* source = nullptr;
    // 이번 전처리에서 #pragma once를 만났다.
    bool once = false;
    // 캐시가 상한을 넘어 이 전처리만 쓰는 원문이다(끝날 때 돌려준다).
    bool transient = false;
};

struct Conditional {
    uint32 line = 0;
    // 바깥이 활성인가.
    bool parentActive = false;
    // 지금 갈래가 활성인가.
    bool active = false;
    // 앞 갈래 가운데 참인 것이 있었다(뒤 #elif·#else는 활성이 아니다).
    bool taken = false;
    bool sawElse = false;
};

// 함수형 매크로 호출이 줄을 넘을 때 같은 파일의 다음 원문 줄을 더 읽는다. 지시문 줄 앞에서 멈춘다.
class FileFeeder final : public TokenFeeder {
public:
    FileFeeder(Context& context, const LexedSource& source) noexcept
        : context_(context), source_(source) {
    }

    Outcome More(Array<Token>& tokens) noexcept override {
        while (next < source_.lines.Size()) {
            const LexedLine& line = source_.lines[next];
            if (line.directive != DirectiveKind::None) {
                return Outcome::End;
            }

            ++next;
            ++context_.serial;
            if (line.error != NoLexedIndex) {
                context_.status = source_.errors[line.error];
                return Outcome::Failed;
            }

            if (line.tokenCount == 0) {
                continue;
            }

            if (!source_.AppendTokens(line, context_.serial, tokens)) {
                (void)context_.OutOfMemory(line.firstLine);
                return Outcome::Failed;
            }

            return Outcome::Added;
        }

        if (!source_.end) {
            context_.status = source_.end;
            return Outcome::Failed;
        }

        return Outcome::End;
    }

    // 다음에 읽을 줄의 색인이다.
    usize next = 0;

private:
    Context& context_;
    const LexedSource& source_;
};

class Preprocessor final {
public:
    Preprocessor(Context& context, String& text, ShaderSourceLayout layout,
                 Array<OutputPosition>* positions) noexcept
        : context_(context), writer_(context, text, layout, positions), files_(context.allocator),
          fileIndex_(context.allocator), conditionals_(context.allocator),
          tokens_(context.allocator) {
    }

    ~Preprocessor() noexcept {
        for (const SourceFile& file : files_) {
            if (file.transient) {
                context_.cache.Release(file.source);
            }
        }
    }

    Preprocessor(const Preprocessor&) = delete;
    Preprocessor& operator=(const Preprocessor&) = delete;

    // path를 읽어 처리한다. includeLine은 include 지시문 줄(0이면 엔트리·강제 include — 읽기
    // 오류를 그 파일 위치로 보고한다).
    bool Process(StringView path, uint32 depth, uint32 includeLine) noexcept {
        usize index = 0;
        if (!LoadFile(path, includeLine, index)) {
            return false;
        }

        if (files_[index].once) {
            return true;
        }

        const StringView previousPath = context_.path;
        context_.path = files_[index].source->path;
        if (!ProcessFile(index, depth)) {
            return false;
        }

        context_.path = previousPath;
        return true;
    }

    bool Finish() noexcept {
        return writer_.Finish();
    }

    Span<const SourceFile> Files() const noexcept {
        return files_.View();
    }

private:
    bool LoadFile(StringView path, uint32 includeLine, usize& index) noexcept {
        if (const uint32* found = fileIndex_.Find(path)) {
            index = *found;
            return true;
        }

        const ShaderGeneratedInclude* memory = nullptr;
        for (const ShaderGeneratedInclude& generated : context_.generated) {
            if (!generated.contents.IsEmpty() && generated.virtualPath == path) {
                memory = &generated;
                break;
            }
        }

        // 메모리 원문(16.2절 SSD52 — 트리의 <루트>/Generated/ 자리)의 크기도 파일과 같은 한도다.
        if (memory != nullptr && memory->contents.ByteCount() > context_.limits.fileBytes) {
            return context_.Fail(ShaderSourceError::FileTooLarge, includeLine,
                                 "generated shader source is too large", path);
        }

        SourceFile file;
        file.source = memory != nullptr
                          ? context_.cache.GetGenerated(path, memory->contents, file.transient)
                          : context_.cache.GetFile(path, file.transient);
        if (file.source == nullptr) {
            return context_.OutOfMemory(includeLine);
        }

        index = files_.Size();
        if (!files_.TryPushBack(file)) {
            if (file.transient) {
                context_.cache.Release(file.source);
            }

            return context_.OutOfMemory(includeLine);
        }

        if (!fileIndex_.Insert(file.source->path, static_cast<uint32>(index))) {
            return context_.OutOfMemory(includeLine);
        }

        const ShaderSourceStatus& loaded = file.source->loadStatus;
        if (!loaded) {
            if (includeLine == 0) {
                context_.status = loaded;
                return false;
            }

            return context_.Fail(loaded.code, includeLine, StringView(loaded.message), path);
        }

        if (!file.source->normalizeStatus) {
            context_.status = file.source->normalizeStatus;
            return false;
        }

        return true;
    }

    bool Active() const noexcept {
        return conditionals_.IsEmpty() || conditionals_[conditionals_.Size() - 1].active;
    }

    // 줄의 식별자 가운데 지금 정의된 매크로가 있는가. 없으면 전개가 글을 바꾸지 않는다.
    bool UsesMacro(const LexedSource& source, const LexedLine& line) const noexcept {
        const uint32* names = source.names.Data() + line.firstName;
        const uint32* defined = context_.macroBySymbol.Data();
        const usize size = context_.macroBySymbol.Size();
        for (uint32 index = 0; index < line.nameCount; ++index) {
            if (names[index] < size && defined[names[index]] != 0) {
                return true;
            }
        }

        return false;
    }

    bool ProcessFile(usize fileIndex, uint32 depth) noexcept {
        // files_는 안쪽 include가 늘릴 수 있으므로 원문만 잡는다.
        const LexedSource& source = files_[fileIndex].source->lexed;
        FileFeeder feeder(context_, source);
        const usize base = conditionals_.Size();
        while (feeder.next < source.lines.Size()) {
            const LexedLine& line = source.lines[feeder.next++];
            const uint32 serial = ++context_.serial;
            if (line.directive != DirectiveKind::None) {
                if (!Directive(source, line, serial, fileIndex, depth, base)) {
                    return false;
                }

                // 비활성 구역은 같은 깊이의 다음 갈래로 건너뛴다.
                if (!Active() && source.balanced && IsConditional(line.directive) &&
                    line.link != NoLexedIndex) {
                    feeder.next = line.link;
                }

                continue;
            }

            if (!Active()) {
                continue;
            }

            if (line.error != NoLexedIndex) {
                context_.status = source.errors[line.error];
                return false;
            }

            if (line.tokenCount == 0) {
                continue;
            }

            if (!line.expand && !UsesMacro(source, line)) {
                bool written = false;
                if (!writer_.PutWholeLine(source, line, serial, written)) {
                    return false;
                }

                if (written) {
                    continue;
                }
            }

            // 남은 토큰이 없으므로 한 줄 동안의 텍스트·숨김 집합을 비운다.
            context_.scratch.Reset();
            context_.hideSets.Reset();
            context_.expandedBytes = 0;
            tokens_.Clear();
            if (!source.AppendTokens(line, serial, tokens_)) {
                return context_.OutOfMemory(line.firstLine);
            }

            if (!ExpandTokens(context_, tokens_, writer_, &feeder, 0)) {
                return false;
            }
        }

        if (!source.end) {
            context_.status = source.end;
            return false;
        }

        if (conditionals_.Size() > base) {
            return context_.Fail(ShaderSourceError::UnbalancedConditional,
                                 conditionals_[conditionals_.Size() - 1].line,
                                 "unterminated conditional directive");
        }

        return true;
    }

    static bool IsConditional(DirectiveKind kind) noexcept {
        return kind >= DirectiveKind::If && kind <= DirectiveKind::Endif;
    }

    static StringView BranchName(DirectiveKind kind) noexcept {
        return kind == DirectiveKind::Elif   ? StringView("elif")
               : kind == DirectiveKind::Else ? StringView("else")
                                             : StringView("endif");
    }

    bool Directive(const LexedSource& source, const LexedLine& line, uint32 serial, usize fileIndex,
                   uint32 depth, usize base) noexcept {
        const DirectiveKind kind = line.directive;
        const bool opens = kind == DirectiveKind::If || kind == DirectiveKind::Ifdef ||
                           kind == DirectiveKind::Ifndef;
        const bool branch = IsConditional(kind) && !opens;
        if (!Active()) {
            if (opens) {
                Conditional skipped;
                skipped.line = line.firstLine;
                skipped.taken = true;
                if (!conditionals_.TryPushBack(skipped)) {
                    return context_.OutOfMemory(line.firstLine);
                }

                return true;
            }

            // 비활성 구역의 다른 지시문은 보지 않는다.
            return !branch || Branch(source, line, base);
        }

        if (line.error != NoLexedIndex) {
            context_.status = source.errors[line.error];
            return false;
        }

        if (line.tokenCount == 1) {
            return true;
        }

        const uint32 at = line.firstLine;
        if (kind == DirectiveKind::Define) {
            const LexedDefine& define = source.defines[line.link];
            if (define.error != NoLexedIndex) {
                context_.status = source.errors[define.error];
                return false;
            }

            return RegisterMacro(context_, define.definition, at);
        }

        Array<Token> tokens(context_.allocator);
        if (!source.AppendTokens(line, serial, tokens)) {
            return context_.OutOfMemory(at);
        }

        if (tokens[1].kind != TokenKind::Identifier) {
            return context_.Fail(ShaderSourceError::InvalidDirective, at,
                                 "invalid preprocessing directive", tokens[1].text);
        }

        const Span<const Token> rest = tokens.View().Mid(2);
        switch (kind) {
        case DirectiveKind::Undef:
            return UndefineMacro(context_, rest, at);
        case DirectiveKind::Include:
            return Include(rest, at, depth);
        case DirectiveKind::IncludeNext:
            return context_.Fail(ShaderSourceError::UnsupportedInclude, at,
                                 "#include_next is not supported");
        case DirectiveKind::Pragma:
            if (rest.Size() == 1 && rest[0].kind == TokenKind::Identifier &&
                rest[0].text == StringView("once")) {
                files_[fileIndex].once = true;
                return true;
            }

            return writer_.PutPragma(at, line.text, serial);
        case DirectiveKind::If:
        case DirectiveKind::Ifdef:
        case DirectiveKind::Ifndef:
            return OpenConditional(kind, rest, at);
        case DirectiveKind::Elif:
        case DirectiveKind::Else:
        case DirectiveKind::Endif:
            return Branch(source, line, base);
        case DirectiveKind::Error: {
            StringView message;
            if (rest.Size() > 0) {
                const char* begin = rest[0].text.Data();
                const Token& last = rest[rest.Size() - 1];
                message = StringView(
                    begin, static_cast<usize>(last.text.Data() + last.text.ByteCount() - begin));
            }

            return context_.Fail(ShaderSourceError::ErrorDirective, at, "#error", message);
        }
        case DirectiveKind::None:
        case DirectiveKind::Define:
        case DirectiveKind::Other:
            break;
        }

        return context_.Fail(ShaderSourceError::InvalidDirective, at,
                             "unsupported preprocessing directive", tokens[1].text);
    }

    bool OpenConditional(DirectiveKind kind, Span<const Token> rest, uint32 line) noexcept {
        bool value = false;
        if (kind == DirectiveKind::If) {
            if (!EvaluateCondition(context_, rest, line, value)) {
                return false;
            }
        } else {
            if (rest.Size() != 1 || rest[0].kind != TokenKind::Identifier) {
                return context_.Fail(ShaderSourceError::InvalidDirective, line,
                                     "#ifdef and #ifndef take exactly one macro name");
            }

            if (IsCompilerBuiltinName(rest[0].text)) {
                return context_.Fail(ShaderSourceError::CompilerBuiltinInCondition, line,
                                     "compiler built-in names cannot be used in preprocessor "
                                     "conditions; use the ROCKS_* defines",
                                     rest[0].text);
            }

            const bool defined = context_.FindMacro(rest[0].symbol) != nullptr;
            value = kind == DirectiveKind::Ifdef ? defined : !defined;
        }

        Conditional conditional;
        conditional.line = line;
        conditional.parentActive = true;
        conditional.active = value;
        conditional.taken = value;
        if (!conditionals_.TryPushBack(conditional)) {
            return context_.OutOfMemory(line);
        }

        return true;
    }

    bool Branch(const LexedSource& source, const LexedLine& line, usize base) noexcept {
        const DirectiveKind kind = line.directive;
        const StringView name = BranchName(kind);
        const uint32 at = line.firstLine;
        if (conditionals_.Size() <= base) {
            return context_.Fail(ShaderSourceError::UnbalancedConditional, at,
                                 "conditional directive without #if", name);
        }

        Conditional& current = conditionals_[conditionals_.Size() - 1];
        if (kind == DirectiveKind::Endif) {
            (void)conditionals_.TryPopBack();
            return true;
        }

        if (current.sawElse) {
            return context_.Fail(ShaderSourceError::UnbalancedConditional, at,
                                 "conditional directive after #else", name);
        }

        if (kind == DirectiveKind::Else) {
            current.sawElse = true;
            current.active = current.parentActive && !current.taken;
            current.taken = true;
            return true;
        }

        // #elif: 바깥이 활성이고 앞 갈래가 모두 거짓일 때만 식을 계산한다.
        if (!current.parentActive || current.taken) {
            current.active = false;
            return true;
        }

        if (line.error != NoLexedIndex) {
            context_.status = source.errors[line.error];
            return false;
        }

        Array<Token> tokens(context_.allocator);
        if (!source.AppendTokens(line, context_.serial, tokens)) {
            return context_.OutOfMemory(at);
        }

        bool value = false;
        if (!EvaluateCondition(context_, tokens.View().Mid(2), at, value)) {
            return false;
        }

        // 식 계산이 배열을 바꾸지 않으므로 current는 그대로 유효하다.
        current.active = value;
        current.taken = value;
        return true;
    }

    // 상대 include 경로를 포함한 파일 디렉터리에 붙이고 "."·".."를 접는다.
    bool ResolveInclude(StringView spelling, uint32 line, char (&out)[MaxShaderVirtualPathBytes],
                        usize& bytes) noexcept {
        bytes = 0;
        const auto append = [&out, &bytes](StringView part) noexcept {
            if (bytes + part.ByteCount() >= MaxShaderVirtualPathBytes) {
                return false;
            }

            if (!part.IsEmpty()) {
                platform::MemoryCopy(out + bytes, part.Data(), part.ByteCount());
            }

            bytes += part.ByteCount();
            return true;
        };
        if (spelling.Data()[0] == '/') {
            if (!append(spelling)) {
                return context_.Fail(ShaderSourceError::InvalidPath, line,
                                     "include path is too long", spelling);
            }

            return true;
        }

        // 포함한 파일의 디렉터리(마지막 '/'까지)에서 시작한다.
        const StringView includer = context_.path;
        usize directory = includer.ByteCount();
        while (directory > 0 && includer.Data()[directory - 1] != '/') {
            --directory;
        }

        if (!append(StringView(includer.Data(), directory > 0 ? directory - 1 : 0))) {
            return context_.Fail(ShaderSourceError::InvalidPath, line, "include path is too long",
                                 spelling);
        }

        usize cursor = 0;
        while (cursor <= spelling.ByteCount()) {
            usize end = cursor;
            while (end < spelling.ByteCount() && spelling.Data()[end] != '/') {
                ++end;
            }

            const StringView component(spelling.Data() + cursor, end - cursor);
            cursor = end + 1;
            if (component == StringView(".")) {
                continue;
            }

            if (component == StringView("..")) {
                while (bytes > 0 && out[bytes - 1] != '/') {
                    --bytes;
                }

                if (bytes == 0) {
                    return context_.Fail(ShaderSourceError::InvalidPath, line,
                                         "include path leaves the virtual root", spelling);
                }

                --bytes;
                continue;
            }

            if (component.IsEmpty()) {
                return context_.Fail(ShaderSourceError::InvalidPath, line,
                                     "include path has an empty component", spelling);
            }

            if (!append(StringView("/")) || !append(component)) {
                return context_.Fail(ShaderSourceError::InvalidPath, line,
                                     "include path is too long", spelling);
            }
        }

        return true;
    }

    bool Include(Span<const Token> rest, uint32 line, uint32 depth) noexcept {
        if (rest.IsEmpty()) {
            return context_.Fail(ShaderSourceError::InvalidDirective, line,
                                 "#include expects \"FILENAME\"");
        }

        const Token& target = rest[0];
        if (IsPunctuator(target, "<")) {
            return context_.Fail(ShaderSourceError::UnsupportedInclude, line,
                                 "#include <...> is not supported; use a quoted virtual path");
        }

        if (target.kind == TokenKind::Identifier) {
            return context_.Fail(ShaderSourceError::UnsupportedInclude, line,
                                 "macro-expanded #include is not supported", target.text);
        }

        if (target.kind != TokenKind::String || target.text.Data()[0] != '"' || rest.Size() != 1 ||
            target.text.ByteCount() <= 2) {
            return context_.Fail(ShaderSourceError::InvalidDirective, line,
                                 "#include expects a single quoted path");
        }

        const StringView spelling(target.text.Data() + 1, target.text.ByteCount() - 2);
        const bool driveLetter = spelling.ByteCount() >= 2 && spelling.Data()[1] == ':';
        bool backslash = false;
        for (const char value : spelling) {
            backslash = backslash || value == '\\';
        }

        if (driveLetter || backslash) {
            return context_.Fail(ShaderSourceError::UnsupportedInclude, line,
                                 "operating system paths cannot be included; use a virtual path",
                                 spelling);
        }

        char resolved[MaxShaderVirtualPathBytes];
        usize bytes = 0;
        if (!ResolveInclude(spelling, line, resolved, bytes)) {
            return false;
        }

        StringView path(resolved, bytes);
        if (const ShaderSourceStatus valid = ValidateShaderVirtualPath(path); !valid) {
            return context_.Fail(valid.code, line, StringView(valid.message), path);
        }

        // 생성 include 연결이면 연결 대상 파일을 읽는다(RenderBase 10.6절 2항).
        for (const ShaderGeneratedInclude& generated : context_.generated) {
            if (generated.virtualPath != path) {
                continue;
            }

            if (!generated.contents.IsEmpty()) {
                // 메모리 원문은 경로를 바꾸지 않는다(LoadFile이 contents를 읽는다).
                if (!generated.sourcePath.IsEmpty()) {
                    return context_.Fail(ShaderSourceError::InvalidArgument, line,
                                         "a generated include is either a link or memory "
                                         "contents",
                                         path);
                }

                break;
            }

            if (const ShaderSourceStatus valid = ValidateShaderVirtualPath(generated.sourcePath);
                !valid) {
                return context_.Fail(valid.code, line, StringView(valid.message),
                                     generated.sourcePath);
            }

            path = generated.sourcePath;
            break;
        }

        if (depth + 1 > context_.limits.includeDepth) {
            return context_.Fail(ShaderSourceError::IncludeDepthExceeded, line,
                                 "#include nested too deeply", path);
        }

        return Process(path, depth + 1, line);
    }

    Context& context_;
    OutputWriter writer_;
    Array<SourceFile> files_;
    HashMap<StringView, uint32> fileIndex_;
    Array<Conditional> conditionals_;
    // 펼칠 줄의 토큰이다(줄마다 다시 쓴다).
    Array<Token> tokens_;
};

// 정의를 이름 byte 순으로 적용한다(같은 이름은 DuplicateDefine).
bool ApplyDefines(Context& context, Span<const ShaderDefine> defines) noexcept {
    Array<usize> order(context.allocator);
    for (usize index = 0; index < defines.Size(); ++index) {
        if (!order.TryPushBack(index)) {
            return context.OutOfMemory(0);
        }
    }

    order.Sort([&defines](usize left, usize right) noexcept {
        return StringView::CompareBytes(defines[left].name, defines[right].name) < 0;
    });
    for (const usize index : order) {
        if (!DefinePredefined(context, defines[index].name, defines[index].value)) {
            return false;
        }
    }

    return true;
}

} // namespace preprocess_driver_detail

bool RunPreprocessor(Context& context, StringView entryPath, Span<const ShaderDefine> defines,
                     ShaderSourceLayout layout, PreprocessedShader& out,
                     Array<OutputPosition>* positions) noexcept {
    using namespace preprocess_driver_detail;
    context.path = entryPath;
    if (const ShaderSourceStatus valid = ValidateShaderVirtualPath(entryPath); !valid) {
        context.status = valid;
        return false;
    }

    if (!entryPath.EndsWith(EntryExtension, StringComparison::CaseSensitive)) {
        return context.Fail(ShaderSourceError::InvalidArgument, 0,
                            "shader entry file must be a .rsf file", entryPath);
    }

    if (!DefineBuiltins(context) || !ApplyDefines(context, defines)) {
        return false;
    }

    Preprocessor preprocessor(context, out.text, layout, positions);
    if (!preprocessor.Process(StringView(ShaderPlatformHeaderPath), 1, 0) ||
        !preprocessor.Process(entryPath, 0, 0) || !preprocessor.Finish()) {
        return false;
    }

    // include 폐포: 읽은 파일 전부, 가상 경로 byte 순.
    for (const SourceFile& file : preprocessor.Files()) {
        ShaderIncludeFile* entry = nullptr;
        if (auto added = out.includes.TryEmplaceBack(out.text.GetAllocator()); added) {
            entry = added.Value();
        } else {
            return context.OutOfMemory(0);
        }

        entry->hash = file.source->hash;
        if (!entry->virtualPath.TryAssign(file.source->path)) {
            return context.OutOfMemory(0);
        }
    }

    out.includes.Sort([](const ShaderIncludeFile& left, const ShaderIncludeFile& right) noexcept {
        return StringView::CompareBytes(left.virtualPath.View(), right.virtualPath.View()) < 0;
    });
    return true;
}

} // namespace preprocess_detail

ShaderSourceStatus PreprocessShader(const ShaderSourceTree& tree, StringView entryPath,
                                    Span<const ShaderDefine> defines, PreprocessedShader& out,
                                    const ShaderPreprocessLimits& limits,
                                    Span<const ShaderGeneratedInclude> generated,
                                    ShaderSourceCache* cache, ShaderSourceLayout layout) noexcept {
    using namespace preprocess_detail;
    out.Reset();
    if (cache != nullptr && (&cache->Tree() != &tree || cache->FileBytes() != limits.fileBytes)) {
        return source_detail::MakeSourceStatus(
            ShaderSourceError::InvalidArgument, entryPath, 0,
            "the shader source cache belongs to another tree or file size limit");
    }

    if (cache == nullptr) {
        // 캐시를 주지 않은 호출도 같은 길을 탄다(이번 호출 동안만 사는 캐시).
        ShaderSourceCache own(tree, out.text.GetAllocator(), limits.fileBytes);
        return PreprocessShader(tree, entryPath, defines, out, limits, generated, &own, layout);
    }

    if (!cache->IsValid()) {
        return source_detail::MakeSourceStatus(ShaderSourceError::OutOfMemory, entryPath, 0,
                                               "out of memory");
    }

    Context context(out.text.GetAllocator(), *cache, limits);
    context.generated = generated;
    if (!RunPreprocessor(context, entryPath, defines, layout, out, nullptr)) {
        out.Reset();
        return context.status;
    }

    return ShaderSourceStatus{};
}

} // namespace rocks::shader
