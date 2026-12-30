#include <SparksCompiler/ScriptDeclarations.h>

#include <ContentHashing/ContentHasher.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Hash/Crc32.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Lexer.h>
#include <SparksCompiler/Source.h>
#include <SparksCompiler/SyntaxTree.h>
#include "CompilerVersion.h"

namespace rocks::sparks {

namespace {

constexpr uint8 DeclarationsMagic[4] = {'S', 'P', 'D', 'L'};
constexpr uint32 DeclarationsFormatVersion = 1;
constexpr usize DeclarationsCrcBytes = 4;

constexpr uint32 MaxDeclarationFiles = 65536;
constexpr uint32 MaxDeclarationPathBytes = 4096;
constexpr uint32 MaxDeclarationTextBytes = 64u * 1024 * 1024;
constexpr usize MaxDeclarationsBytes = usize{256} * 1024 * 1024;

// 파일 하나의 고정 칸(종류, 패키지, 길이 둘) byte 수다.
constexpr usize DeclarationRowBytes = 4 * 4;

Span<const uint8> BytesOf(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

void WriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(BytesOf(text));
}

// 길이가 limit 안인 글자를 읽는다. 아니면 reader를 실패로 둔다.
StringView ReadText(ByteReader& reader, uint32 limit) noexcept {
    const uint32 bytes = reader.ReadU32LE();
    if (bytes > limit) {
        reader.MarkFailed();
    }

    const Span<const uint8> text = reader.Take(reader.Failed() ? 0 : bytes);
    return StringView(reinterpret_cast<const char*>(text.Data()), text.Size());
}

// 모듈 원문에서 선언만 남긴다. 함수와 handler의 본문은 `{ }`가 되고 주석은 없어진다. 떨어져 있던
// 토큰 사이에는 빈칸 하나를 둔다.
Result<void> KeepDeclarations(Allocator& allocator, StringView path, StringView text,
                              StringBuilderBase& out) noexcept {
    SourceSet sources(allocator);
    DiagnosticList diagnostics(allocator);
    auto id = sources.TryAdd(path, text, diagnostics);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    if (!sources.Get(id.Value()).IsUsable()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 구문 트리의 토큰은 타입 인자를 닫는 `>=`를 고쳐 둔 것이라 원문의 토큰을 따로 읽는다.
    SyntaxTree tree(allocator);
    Array<Token> tokens(allocator);
    if (auto parsed = ParseFile(sources, id.Value(), diagnostics, tree); !parsed) {
        return parsed;
    }

    if (!diagnostics.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto read = Tokenize(sources, id.Value(), diagnostics, tokens); !read) {
        return read;
    }

    // 본문의 여는 `{`와 닫는 `}`의 위치다. 본문은 원문 순서이고 겹치지 않는다.
    Array<SourceSpan> bodies(allocator);
    auto collect = [&](uint32 node) noexcept -> Result<void> {
        const SyntaxKind kind = tree.Node(node).kind;
        const uint32 block = kind == SyntaxKind::Function  ? tree.Child(node, 5)
                             : kind == SyntaxKind::Handler ? tree.Child(node, 4)
                                                           : NoNode;
        return block == NoNode ? Result<void>::Success()
                               : bodies.TryPushBack(tree.Node(block).span);
    };
    for (const uint32 declaration : tree.Children(tree.Child(tree.Root(), 1))) {
        if (auto collected = collect(declaration); !collected) {
            return collected;
        }

        const SyntaxKind kind = tree.Node(declaration).kind;
        const uint32 members = kind == SyntaxKind::Class    ? tree.Child(declaration, 4)
                               : kind == SyntaxKind::Struct ? tree.Child(declaration, 3)
                                                            : NoNode;
        if (members == NoNode) {
            continue;
        }

        for (const uint32 member : tree.Children(members)) {
            if (auto collected = collect(member); !collected) {
                return collected;
            }
        }
    }

    usize body = 0;
    uint32 end = tokens.IsEmpty() ? 0 : tokens[0].span.begin; // 앞 토큰의 끝
    for (const Token& token : tokens) {
        while (body < bodies.Size() && token.span.begin >= bodies[body].end) {
            ++body;
        }

        if (token.kind == TokenKind::EndOfFile || token.kind == TokenKind::DocComment ||
            (body < bodies.Size() && token.span.begin > bodies[body].begin &&
             token.span.end < bodies[body].end)) {
            continue;
        }

        if (token.span.begin != end && out.ByteCount() != 0) {
            out.Append(" ");
        }

        out.Append(text.SliceBytes(token.span.begin, token.span.end - token.span.begin));
        end = token.span.end;
    }

    return out.Status();
}

} // namespace

ContentHash HashScriptProgram(Span<const BytecodeModule* const> modules) noexcept {
    ContentHasher hasher;
    uint8 word[4] = {};
    for (const BytecodeModule* module : modules) {
        const StringView path =
            module->path == NoBytecodeIndex ? StringView() : module->String(module->path);
        StoreLittleEndian<uint32>(word, static_cast<uint32>(path.ByteCount()));
        hasher.Update(Span<const uint8>(word, sizeof(word)));
        hasher.Update(BytesOf(path));
        hasher.Update(Span<const uint8>(module->interfaceHash, BytecodeHashBytes));
    }

    return hasher.Finish();
}

ScriptDeclarations::ScriptDeclarations(Allocator& allocator) noexcept
    : allocator_(&allocator), files_(allocator) {
}

bool ScriptDeclarations::Accepts(DeclarationKind kind, uint32 package,
                                 StringView path) const noexcept {
    if (kind >= DeclarationKind::Count || path.IsEmpty() ||
        (!files_.IsEmpty() && kind < files_[files_.Size() - 1].kind)) {
        return false;
    }

    switch (kind) {
    case DeclarationKind::Manifest:
        return package == packages_;
    case DeclarationKind::Ids:
    case DeclarationKind::Module:
        return package < packages_;
    default:
        return package == 0;
    }
}

Result<void> ScriptDeclarations::Append(DeclarationKind kind, uint32 package, StringView path,
                                        StringView text) noexcept {
    DeclarationFile file(*allocator_);
    file.kind = kind;
    file.package = package;
    if (auto copied = file.path.TryAssign(path); !copied) {
        return copied;
    }

    if (auto copied = file.text.TryAssign(text); !copied) {
        return copied;
    }

    if (auto pushed = files_.TryPushBack(Move(file)); !pushed) {
        return pushed;
    }

    packages_ += kind == DeclarationKind::Manifest ? 1 : 0;
    return Result<void>::Success();
}

Result<void> ScriptDeclarations::Add(DeclarationKind kind, uint32 package, StringView path,
                                     StringView text) noexcept {
    if (!Accepts(kind, package, path)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (files_.Size() >= MaxDeclarationFiles || path.ByteCount() > MaxDeclarationPathBytes ||
        text.ByteCount() > MaxDeclarationTextBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (kind != DeclarationKind::Module) {
        return Append(kind, package, path, text);
    }

    StringBuilder<> kept(*allocator_);
    if (auto reduced = KeepDeclarations(*allocator_, path, text, kept); !reduced) {
        return reduced;
    }

    return Append(kind, package, path, kept.View());
}

Result<void> ScriptDeclarations::Write(const ContentHash& program,
                                       Array<uint8>& out) const noexcept {
    out.Clear();
    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(DeclarationsMagic, sizeof(DeclarationsMagic)));
    writer.WriteU32LE(DeclarationsFormatVersion);
    WriteText(writer, SparksCompilerVersion);
    writer.WriteBytes(Span<const uint8>(program.bytes, ContentHash::Bytes));
    writer.WriteU32LE(static_cast<uint32>(files_.Size()));
    for (const DeclarationFile& file : files_) {
        writer.WriteU32LE(static_cast<uint32>(file.kind));
        writer.WriteU32LE(file.package);
        WriteText(writer, file.path.View());
        WriteText(writer, file.text.View());
        if (writer.Size() > MaxDeclarationsBytes - DeclarationsCrcBytes) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    if (!writer.Failed()) {
        writer.WriteU32LE(Crc32(out.View()));
    }

    return writer.Status();
}

Result<void> ScriptDeclarations::Read(Span<const uint8> bytes, const ContentHash& program,
                                      StringBuilderBase& reason) noexcept {
    files_.Clear();
    packages_ = 0;
    const auto fail = [&](ErrorCode error, StringView why) noexcept {
        files_.Clear();
        packages_ = 0;
        if (!why.IsEmpty()) {
            reason.AppendFormat("the Sparks declarations cannot be used: {}", why);
        }

        return Result<void>::Failure(error);
    };
    if (bytes.Size() > MaxDeclarationsBytes) {
        return fail(ErrorCode::CorruptData, "the file is larger than 256 MiB");
    }

    ByteReader reader(bytes);
    const Span<const uint8> magic = reader.Take(sizeof(DeclarationsMagic));
    const uint32 format = reader.ReadU32LE();
    if (reader.Failed() ||
        platform::MemoryCompare(magic.Data(), DeclarationsMagic, sizeof(DeclarationsMagic)) != 0) {
        return fail(ErrorCode::CorruptData, "the file does not start with SPDL");
    }

    // 형식 버전은 crc보다 먼저 본다: 다른 버전의 파일은 손상이 아니라 다시 만들 파일이다.
    if (format != DeclarationsFormatVersion) {
        return fail(ErrorCode::Unsupported, "another engine version made the file");
    }

    if (bytes.Size() < reader.Position() + DeclarationsCrcBytes) {
        return fail(ErrorCode::CorruptData, "the file is too short");
    }

    const usize body = bytes.Size() - DeclarationsCrcBytes;
    if (Crc32(bytes.Slice(0, body)) != LoadLittleEndian<uint32>(bytes.Data() + body)) {
        return fail(ErrorCode::CorruptData, "the checksum does not match");
    }

    const usize start = reader.Position();
    reader = ByteReader(bytes.Slice(0, body));
    static_cast<void>(reader.Skip(start)); // 위에서 읽었다
    const StringView compiler = ReadText(reader, MaxDeclarationPathBytes);
    ContentHash made;
    static_cast<void>(reader.ReadInto(Span<uint8>(made.bytes, ContentHash::Bytes)));
    const uint32 count = reader.ReadU32LE();
    if (reader.Failed()) {
        return fail(ErrorCode::CorruptData, "the header is cut off");
    }

    if (compiler != SparksCompilerVersion) {
        return fail(ErrorCode::Unsupported, "another engine version made the file");
    }

    if (!(made == program)) {
        return fail(ErrorCode::Unsupported, "the file belongs to another build of the program");
    }

    if (count > MaxDeclarationFiles || count > reader.Remaining() / DeclarationRowBytes) {
        return fail(ErrorCode::CorruptData, "the file count is out of range");
    }

    for (uint32 at = 0; at < count; ++at) {
        const uint32 kind = reader.ReadU32LE();
        const uint32 package = reader.ReadU32LE();
        const StringView path = ReadText(reader, MaxDeclarationPathBytes);
        const StringView text = ReadText(reader, MaxDeclarationTextBytes);
        if (reader.Failed()) {
            return fail(ErrorCode::CorruptData, "a file entry is cut off");
        }

        if (kind >= static_cast<uint32>(DeclarationKind::Count) ||
            !Accepts(static_cast<DeclarationKind>(kind), package, path)) {
            return fail(ErrorCode::CorruptData, "a file entry is out of order");
        }

        if (auto added = Append(static_cast<DeclarationKind>(kind), package, path, text); !added) {
            return added.Error() == ErrorCode::OutOfMemory
                       ? fail(ErrorCode::OutOfMemory, StringView())
                       : fail(ErrorCode::CorruptData, "a file entry is not UTF-8 text");
        }
    }

    return reader.AtEnd() ? Result<void>::Success()
                          : fail(ErrorCode::CorruptData, "there are bytes after the last file");
}

} // namespace rocks::sparks
