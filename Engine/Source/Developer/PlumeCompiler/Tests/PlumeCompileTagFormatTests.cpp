#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeCompiler/PlumeSystemCompileKey.h>
#include <PlumeSchema/PlumeOutputTagNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU8g2 CompileTags 형식 구역 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.4·9.19.11절 "형식"): 컴파일 결과 → byte → 읽은 데이터 왕복
// (이미터 단계 태그는 이미터 접두, 근원 태그, 편집기 태그는 쓰지 않음, 같은 입력 같은 byte), 태그가
// 없으면 구역 없음, 손으로 만든 구역의 손상 원인마다 CorruptData와 Error 로그(Section·Cause)·out
// 그대로, 양성 손 구역(같은 이름 다른 타입·다른 스크립트), 이미터 개명은 컴파일 키와 태그 이름을
// 함께 바꾼다(태그 생성 포트 Mark의 CompilerTagKey도). 형식 판 9 자료는 거절한다.
namespace rocks::plume_tag_format_test {

using namespace plume_compiler_test;

namespace {

constexpr StringView TagCorrupt = "Compiled Plume system data is corrupt in {Section}: {Cause}";
constexpr StringView TagRenamed = "Renamed";
constexpr StringView TagIdentifier = "Draw";
constexpr float TagMarkRadius = 10.0f;
constexpr usize TagVersionOffset = 4;
// 태그 구역이 없던 형식 판이다(PU8c1 — 9.9.4절).
constexpr uint32 TagOldVersion = 9;
constexpr usize TagBitsPerByte = 8;
constexpr float TagEmitterValue = 1.5f;
constexpr float TagHandValue = 2.5f;
constexpr int32 TagHandInt = 7;
constexpr usize TagTextAlignment = 4;
// 기본 시스템(이미터 A 하나)의 형식 스크립트 수와 번호다(시스템 생성·갱신, A 입자 생성·갱신).
constexpr uint32 TagScripts = 4;
constexpr usize TagSystemUpdate = 1;
constexpr usize TagParticleUpdate = 3;
// 손 구역 첫 태그(시스템 갱신, 이름 "H.V")의 이름 길이·padding 위치다: u32 스크립트 수, u32 태그
// 수 둘(시스템 생성 0·갱신 1) 뒤다.
constexpr usize TagNameLengthAt = 12;
constexpr usize TagNamePaddingAt = 19;
constexpr uint8 TagLargeLength = 0x7F;
constexpr uint8 TagUnknownKind = 2;
constexpr usize TagTruncatedValue = 2;
// 끝 근원 글("S" 한 byte)의 padding 3 byte다.
constexpr usize TagSourcePadding = 3;
constexpr usize TagTrailing = 4;
constexpr char TagBadUtf8[] = {static_cast<char>(0xFF)};

// Plume.OutputTag 노드(핀 pins, 메시지 없음)다.
Guid TagNode(ScriptDoc& doc, std::initializer_list<ScriptPin> pins, bool editorOnly) noexcept {
    PlumeOutputTagNodeProperties properties(doc.env.allocator);
    properties.editorOnly = editorOnly;
    properties.emitMessageOnFailure = false;
    doc.env.Pins(properties.inputs, pins);
    return doc.Add(PlumeNodeKind::OutputTag, properties);
}

// map → nodes… → output 사슬이다.
void TagLink(ScriptDoc& doc, Guid map, std::initializer_list<Guid> nodes, Guid output) noexcept {
    Guid previous = map;
    StringView previousPin = "Output";
    for (const Guid node : nodes) {
        doc.Connect(previous, previousPin, node, "Source");
        previous = node;
        previousPin = "Dest";
    }

    doc.Connect(previous, previousPin, output, "Source");
}

// 이미터 A 하나의 시스템이다. tagged면 이미터 갱신이 태그 T(상수 1.5)를, 입자 갱신이 태그
// S(User.Scale 근원)와 편집기 태그 E를 쓴다. mark면 이미터 갱신이 T 뒤에 태그 생성 포트 함수
// Mark(Identifier Draw)를 부른다. tagged가 아니면 SystemDefaultChains다.
struct TagScene {
    TagScene(PortScriptEnv& envIn, bool tagged, bool mark = false) noexcept
        : env(envIn), emitter(envIn), system(envIn) {
        users[0] = {env.Intern("User.Scale"), PlumeTypes::Float};
        system.userParameters = users;
        if (!tagged) {
            SystemDefaultChains(emitter);
            return;
        }

        ScriptDoc& doc = emitter.doc;
        emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
        const Guid constant = TagNode(doc, {{"T", "float"}}, false);
        doc.SetValue(constant, "T", FloatBytes({TagEmitterValue}));
        if (mark) {
            const Guid port = PortInput(doc, "Port");
            const Guid call =
                PortCall(doc, env.ports.port, "Mark", {{"Identifier", TagIdentifier}});
            doc.Connect(port, "Output", call, "Fixture");
            TagLink(doc, emitter.map, {constant, call}, emitter.emitterUpdate);
        } else {
            TagLink(doc, emitter.map, {constant}, emitter.emitterUpdate);
        }

        emitter.WriteFloat(emitter.particleSpawn, "Particles.Age", SystemSpawnAge);
        const Guid get = doc.MapGet({{"User.Scale", "float"}});
        doc.Connect(emitter.map, "Output", get, "Source");
        const Guid source = TagNode(doc, {{"S", "float"}}, false);
        doc.Connect(get, "User.Scale", source, "S");
        const Guid editor = TagNode(doc, {{"E", "float"}}, true);
        doc.SetValue(editor, "E", FloatBytes({TagEmitterValue}));
        TagLink(doc, emitter.map, {source, editor}, emitter.particleUpdate);
    }

    PlumeSystemCompileRequest Request(StringView name) noexcept {
        entries[0] = emitter.Entry(0, name);
        return system.Request(env, entries);
    }

    PlumeCompiledSystem Compile(StringView name = SystemEmitterA) noexcept {
        entries[0] = emitter.Entry(0, name);
        PlumeCompiledSystem result = system.Compile(env, entries);
        Need(result.succeeded, "tag format compile failed");
        return result;
    }

    Array<uint8> Bytes(StringView name = SystemEmitterA) noexcept {
        Array<uint8> bytes(TestAllocator());
        Need(static_cast<bool>(WritePlumeCompiledSystemData(Compile(name), bytes)),
             "tag format write failed");
        return bytes;
    }

    PortScriptEnv& env;
    SystemEmitterDoc emitter;
    SystemDoc system;
    PlumeUserParameterDecl users[1];
    PlumeSystemCompileEmitter entries[1];
};

const PlumeCompiledTagData* FindData(const Array<PlumeCompiledTagData>& tags, StringView name,
                                     PlumeTypeId type) noexcept {
    for (const PlumeCompiledTagData& tag : tags) {
        if (tag.name.View() == name && tag.type == type) {
            return &tag;
        }
    }

    return nullptr;
}

bool SameSpan(Span<const uint8> actual, Span<const uint8> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

bool SameHash(const ContentHash& left, const ContentHash& right) noexcept {
    return SameSpan(Span<const uint8>(left.bytes, ContentHash::Bytes),
                    Span<const uint8>(right.bytes, ContentHash::Bytes));
}

// 손으로 만든 태그 하나다(script는 형식 스크립트 번호).
struct HandTag {
    usize script = TagSystemUpdate;
    StringView name = "H.V";
    StringView type = "float";
    uint8 kind = 0;
    uint8 reserved = 0;
    uint16 zero = 0;
    Span<const uint8> value;
    StringView source;
};

void TagText(ByteWriter& writer, Span<const uint8> bytes) noexcept {
    writer.WriteU32LE(static_cast<uint32>(bytes.Size()));
    writer.WriteBytes(bytes);
    const usize rest = writer.Size() % TagTextAlignment;
    writer.WriteZeros(rest == 0 ? 0 : TagTextAlignment - rest);
}

void TagText(ByteWriter& writer, StringView text) noexcept {
    TagText(writer,
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// scriptCount개 스크립트의 CompileTags 구역 byte다(태그는 script 번호대로 나뉜다).
Array<uint8> TagSection(Span<const HandTag> tags, uint32 scriptCount = TagScripts) noexcept {
    Array<uint8> bytes(TestAllocator());
    ByteWriter writer(bytes);
    writer.WriteU32LE(scriptCount);
    for (usize script = 0; script < scriptCount; ++script) {
        uint32 count = 0;
        for (const HandTag& tag : tags) {
            count += tag.script == script ? 1 : 0;
        }

        writer.WriteU32LE(count);
        for (const HandTag& tag : tags) {
            if (tag.script != script) {
                continue;
            }

            TagText(writer, tag.name);
            TagText(writer, tag.type);
            writer.WriteU8(tag.kind);
            writer.WriteU8(tag.reserved);
            writer.WriteU16LE(tag.zero);
            if (tag.kind == 1) {
                TagText(writer, tag.source);
            } else {
                TagText(writer, tag.value);
            }
        }
    }

    Need(static_cast<bool>(writer.Status()), "tag section write failed");
    return bytes;
}

// valid의 CompileTags 구역을 section으로 바꾼 형식 byte다(빈 배열이면 구역이 없다).
Array<uint8> TagRebuild(const Array<uint8>& valid, const Array<uint8>& section) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "tag format base did not frame");
    PlumeCompiledSectionView views[PlumeCompiledSectionCount];
    usize count = 0;
    for (uint32 kind = 1; kind <= PlumeCompiledSectionCount; ++kind) {
        const auto sectionKind = static_cast<PlumeCompiledSection>(kind);
        Span<const uint8> bytes = sections.Get(sectionKind);
        if (sectionKind == PlumeCompiledSection::CompileTags) {
            bytes = section.View();
        }

        if (!bytes.IsEmpty()) {
            views[count++] = PlumeCompiledSectionView{sectionKind, bytes};
        }
    }

    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(
             WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(views, count), bytes)),
         "tag format bytes were not framed");
    return bytes;
}

// section으로 바꾼 형식 byte가 cause로 거절되고 out이 그대로인가.
bool TagRejects(const Array<uint8>& base, const Array<uint8>& section, StringView cause) noexcept {
    const Array<uint8> bytes = TagRebuild(base, section);
    PlumeCompiledSystemData data;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=CompileTags;Cause=") && expected.TryAppend(cause) &&
             expected.TryAppend(";"),
         "tag format text failed");
    return !read && read.Error() == ErrorCode::CorruptData && data.emitters.IsEmpty() &&
           logs.CountWith(LogLevel::Error, TagCorrupt, expected.View()) == 1;
}

bool TagRejects(const Array<uint8>& base, std::initializer_list<HandTag> tags,
                StringView cause) noexcept {
    return TagRejects(base, TagSection(Span<const HandTag>(tags.begin(), tags.size())), cause);
}

} // namespace

TEST(PlumeCompiler_CompileTagsRoundTrip) {
    // 이미터 갱신 태그는 시스템 갱신 스크립트에 "A.T"로, 입자 갱신 근원 태그는 근원 이름과 함께
    // 읽힌다. 편집기 태그 E는 컴파일 결과에만 있고 형식에 쓰지 않는다. 같은 입력은 같은 byte다.
    PortScriptEnv env;
    TagScene scene(env, true);
    const PlumeCompiledSystem compiled = scene.Compile();
    REQUIRE(compiled.systemUpdate.compileTags.Size() == 1);
    CHECK(compiled.systemUpdate.compileTags[0].name.View() == "A.T");
    REQUIRE(compiled.emitters.Size() == 1);
    CHECK(compiled.emitters[0].particleUpdate.compileTags.Size() == 1);
    REQUIRE(compiled.emitters[0].particleUpdate.compileTagsEditorOnly.Size() == 1);
    CHECK(compiled.emitters[0].particleUpdate.compileTagsEditorOnly[0].name.View() == "E");

    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    const Array<uint8> again = scene.Bytes();
    CHECK(SameSpan(bytes.View(), again.View()));
    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(bytes.View(), sections)));
    CHECK(!sections.Get(PlumeCompiledSection::CompileTags).IsEmpty());

    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(data.systemSpawn.compileTags.IsEmpty());
    REQUIRE(data.systemUpdate.compileTags.Size() == 1);
    const PlumeCompiledTagData* constant =
        FindData(data.systemUpdate.compileTags, "A.T", PlumeTypes::Float);
    REQUIRE(constant != nullptr);
    CHECK(constant->source.IsEmpty());
    CHECK(SameSpan(constant->value.View(), FloatBytes({TagEmitterValue}).View()));
    REQUIRE(data.emitters.Size() == 1);
    CHECK(data.emitters[0].particleSpawn.compileTags.IsEmpty());
    REQUIRE(data.emitters[0].particleUpdate.compileTags.Size() == 1);
    const PlumeCompiledTagData* source =
        FindData(data.emitters[0].particleUpdate.compileTags, "S", PlumeTypes::Float);
    REQUIRE(source != nullptr);
    CHECK(source->value.IsEmpty());
    CHECK(source->source.View() == "User.Scale");
    CHECK(FindData(data.emitters[0].particleUpdate.compileTags, "E", PlumeTypes::Float) == nullptr);

    float found = 0.0f;
    auto lookup = PlumeFindCompileTag(data, data.systemUpdate, "A.T", PlumeTypes::Float, nullptr,
                                      Span<uint8>(reinterpret_cast<uint8*>(&found), sizeof(found)));
    REQUIRE(static_cast<bool>(lookup));
    CHECK(lookup.Value());
    CHECK(found == TagEmitterValue);
}

TEST(PlumeCompiler_CompileTagsAbsent) {
    // 태그가 하나도 없으면 구역을 쓰지 않고(정규 꼴), 읽은 스크립트는 태그가 비어 있다.
    PortScriptEnv env;
    TagScene scene(env, false);
    const Array<uint8> bytes = scene.Bytes();
    PlumeCompiledSections sections;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystem(bytes.View(), sections)));
    CHECK(sections.Get(PlumeCompiledSection::CompileTags).IsEmpty());
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    CHECK(data.systemSpawn.compileTags.IsEmpty());
    CHECK(data.systemUpdate.compileTags.IsEmpty());
    REQUIRE(data.emitters.Size() == 1);
    CHECK(data.emitters[0].particleSpawn.compileTags.IsEmpty());
    CHECK(data.emitters[0].particleUpdate.compileTags.IsEmpty());
}

TEST(PlumeCompiler_CompileTagsHandReads) {
    // 같은 이름의 다른 타입 태그(한 스크립트)와 다른 스크립트의 같은 이름 태그는 받는다. 근원
    // 태그는 근원 이름만 검사한다(비지 않음).
    PortScriptEnv env;
    TagScene scene(env, false);
    const Array<uint8> base = scene.Bytes();
    const Array<uint8> floatValue = FloatBytes({TagHandValue});
    const Array<uint8> intValue = IntBytes({TagHandInt});
    HandTag tags[3];
    tags[0].value = floatValue.View();
    tags[1].type = "int";
    tags[1].value = intValue.View();
    tags[2].script = TagParticleUpdate;
    tags[2].kind = 1;
    tags[2].source = "User.Scale";
    const Array<uint8> bytes = TagRebuild(base, TagSection(tags));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.systemUpdate.compileTags.Size() == 2);
    CHECK(data.systemUpdate.compileTags[0].type == PlumeTypes::Float);
    CHECK(data.systemUpdate.compileTags[1].type == PlumeTypes::Int);
    CHECK(SameSpan(data.systemUpdate.compileTags[1].value.View(), intValue.View()));
    REQUIRE(data.emitters.Size() == 1);
    REQUIRE(data.emitters[0].particleUpdate.compileTags.Size() == 1);
    CHECK(data.emitters[0].particleUpdate.compileTags[0].source.View() == "User.Scale");

    float found = 0.0f;
    auto lookup = PlumeFindCompileTag(data, data.systemUpdate, "H.V", PlumeTypes::Float, nullptr,
                                      Span<uint8>(reinterpret_cast<uint8*>(&found), sizeof(found)));
    REQUIRE(static_cast<bool>(lookup));
    CHECK(lookup.Value());
    CHECK(found == TagHandValue);
}

TEST(PlumeCompiler_CompileTagsCorrupt) {
    PortScriptEnv env;
    TagScene scene(env, false);
    const Array<uint8> base = scene.Bytes();
    const Array<uint8> floatValue = FloatBytes({TagHandValue});
    const Array<uint8> wideValue = FloatBytes({TagHandValue, TagHandValue});
    HandTag valid;
    valid.value = floatValue.View();

    // 스크립트 수·빈 구역.
    {
        const HandTag tags[] = {valid};
        CHECK(TagRejects(base, TagSection(tags, TagScripts - 1),
                         "the compile tag script count does not match the scripts"));
        CHECK(TagRejects(base, TagSection(tags, TagScripts + 1),
                         "the compile tag script count does not match the scripts"));
        CHECK(TagRejects(base, TagSection(Span<const HandTag>()), "an empty section is present"));
    }

    // 이름·종류·타입·값·근원.
    HandTag tag = valid;
    tag.name = StringView();
    CHECK(TagRejects(base, {tag}, "a compile tag name is empty"));
    tag = valid;
    tag.kind = TagUnknownKind;
    CHECK(TagRejects(base, {tag}, "a compile tag kind is unknown"));
    tag = valid;
    tag.type = "parameterMap";
    CHECK(TagRejects(base, {tag}, "a compile tag type is not a value type"));
    tag = valid;
    tag.type = "PlumeNoSuchType";
    CHECK(TagRejects(base, {tag}, "a type name is not registered"));
    tag = valid;
    tag.value = wideValue.View();
    CHECK(TagRejects(base, {tag}, "a compile tag value size does not match its type"));
    tag = valid;
    tag.value = Span<const uint8>();
    CHECK(TagRejects(base, {tag}, "a compile tag value size does not match its type"));
    tag = valid;
    tag.kind = 1;
    CHECK(TagRejects(base, {tag}, "a compile tag source is empty"));
    tag = valid;
    tag.name = StringView(TagBadUtf8, sizeof(TagBadUtf8));
    CHECK(TagRejects(base, {tag}, "text is not UTF-8"));

    // 한 스크립트에서 같은 이름·타입 둘(근원 태그와 값 태그도 같다).
    HandTag twin = valid;
    twin.kind = 1;
    twin.source = "User.Scale";
    CHECK(TagRejects(base, {valid, valid}, "a compile tag appears twice in a script"));
    CHECK(TagRejects(base, {valid, twin}, "a compile tag appears twice in a script"));

    // 예약 칸.
    tag = valid;
    tag.reserved = 1;
    CHECK(TagRejects(base, {tag}, "a reserved field is not zero"));
    tag = valid;
    tag.zero = 1;
    CHECK(TagRejects(base, {tag}, "a reserved field is not zero"));

    // 틀: padding·길이·남는 byte·잘린 값·잘린 padding.
    const HandTag one[] = {valid};
    Array<uint8> section = TagSection(one);
    section[TagNamePaddingAt] = 1;
    CHECK(TagRejects(base, section, "a padding byte is not zero"));
    section = TagSection(one);
    section[TagNameLengthAt + 3] = TagLargeLength;
    CHECK(TagRejects(base, section, "a length runs past the section"));
    section = TagSection(one);
    for (usize index = 0; index < TagTrailing; ++index) {
        REQUIRE(static_cast<bool>(section.TryPushBack(0)));
    }

    CHECK(TagRejects(base, section, "the section has bytes left over"));
    section = TagSection(one);
    REQUIRE(static_cast<bool>(section.TryResize(section.Size() - TagTruncatedValue)));
    CHECK(TagRejects(base, section, "a value runs past the section"));
    HandTag last = valid;
    last.script = TagParticleUpdate;
    last.kind = 1;
    last.source = "S";
    const HandTag ending[] = {last};
    section = TagSection(ending);
    REQUIRE(static_cast<bool>(section.TryResize(section.Size() - TagSourcePadding)));
    CHECK(TagRejects(base, section, "padding runs past the section"));
}

TEST(PlumeCompiler_CompileTagsEmitterRename) {
    // 이미터 이름은 컴파일 키에 들고, 이미터 단계 태그 이름(형식 byte 포함)이 새 이름으로 바뀐다.
    PortScriptEnv env;
    TagScene scene(env, true, true);
    auto original = ComputePlumeSystemCompileKey(scene.Request(SystemEmitterA));
    auto renamed = ComputePlumeSystemCompileKey(scene.Request(TagRenamed));
    REQUIRE(static_cast<bool>(original));
    REQUIRE(static_cast<bool>(renamed));
    CHECK(!SameHash(original.Value(), renamed.Value()));

    const PlumeCompiledSystem compiled = scene.Compile(TagRenamed);
    REQUIRE(compiled.systemUpdate.externals.Size() == 1);
    const PlumeCompiledExternal& external = compiled.systemUpdate.externals[0];
    REQUIRE(external.specifiers.Size() == 2);
    CHECK(env.Text(external.specifiers[1].key) == PlumeCompilerTagKeySpecifier);
    CHECK(env.Text(external.specifiers[1].value) == "Renamed.Module.Draw");

    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    // T와 Mark 입력 셋(Center·Radius·Visible)이다.
    CHECK(data.systemUpdate.compileTags.Size() == 4);
    CHECK(FindData(data.systemUpdate.compileTags, "Renamed.T", PlumeTypes::Float) != nullptr);
    const PlumeCompiledTagData* radius =
        FindData(data.systemUpdate.compileTags, "Renamed.Module.Draw.Radius", PlumeTypes::Float);
    REQUIRE(radius != nullptr);
    CHECK(SameSpan(radius->value.View(), FloatBytes({TagMarkRadius}).View()));
    CHECK(FindData(data.systemUpdate.compileTags, "A.T", PlumeTypes::Float) == nullptr);
    CHECK(FindData(data.systemUpdate.compileTags, "A.Module.Draw.Radius", PlumeTypes::Float) ==
          nullptr);
}

TEST(PlumeCompiler_CompileTagsOldVersion) {
    // 태그 구역 전 형식 판(9)의 byte는 Unsupported다(다시 쿠킹해야 한다).
    PortScriptEnv env;
    TagScene scene(env, true);
    Array<uint8> bytes = scene.Bytes();
    REQUIRE(bytes.Size() > TagVersionOffset + sizeof(uint32));
    for (usize index = 0; index < sizeof(uint32); ++index) {
        bytes[TagVersionOffset + index] =
            static_cast<uint8>(TagOldVersion >> (index * TagBitsPerByte));
    }

    PlumeCompiledSystemData data;
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    CHECK(!read);
    CHECK(read.Error() == ErrorCode::Unsupported);
    CHECK(data.emitters.IsEmpty());
}

} // namespace rocks::plume_tag_format_test
