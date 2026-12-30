#include <SparksDictionaryExport/SparksDictionaryExport.h>

#include <Config/ConfigContext.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <InputActions/ActionNameDictionary.h>
#include <Tags/TagDictionary.h>

// 리터럴 사전 쓰기다(Docs/Design/ScriptRuntime/24-EI5h.ko.md 28.6절 h2-D3, 25-EI4-Plan.ko.md
// 29.34절 c5-D5).

namespace rocks::sparks {

namespace {

// 사전 파일 형식 번호다(SparksCompiler LiteralDictionaryFormat과 같다 — 왕복 시험이 확인한다).
constexpr int64 ExportedDictionaryFormat = 1;

// 이름 하나다(글자는 ExportNames::text 안).
struct ExportName {
    uint32 offset = 0;
    uint32 length = 0;
    uint32 targetOffset = 0; // redirect 대상 이름
    uint32 targetLength = 0;
    StringView type; // CVar의 Sparks 타입 이름(정적 글자) 또는 에셋 타입 schema 이름(원천 빌림)
};

// 쓰기 전에 모은 이름들이다. 글자를 복사해 두므로 원천의 방문 수명과 무관하다.
struct ExportNames {
    explicit ExportNames(Allocator& allocator) noexcept : text(allocator), names(allocator) {
    }

    StringView Text(uint32 offset, uint32 length) const noexcept {
        return StringView(text.Data() + offset, length);
    }

    bool Store(StringView value, uint32& offset, uint32& length) noexcept {
        offset = static_cast<uint32>(text.Size());
        length = static_cast<uint32>(value.ByteCount());
        if (auto appended = text.TryAppend(Span<const char>(value.Data(), value.ByteCount()));
            !appended) {
            error = appended.Error();
            return false;
        }

        return true;
    }

    bool Add(StringView name, StringView target = StringView(),
             StringView type = StringView()) noexcept {
        ExportName entry;
        entry.type = type;
        if (!Store(name, entry.offset, entry.length) ||
            (!target.IsEmpty() && !Store(target, entry.targetOffset, entry.targetLength))) {
            return false;
        }

        if (auto pushed = names.TryPushBack(entry); !pushed) {
            error = pushed.Error();
            return false;
        }

        return true;
    }

    void Sort() noexcept {
        const ExportNames& self = *this;
        algo::Sort(names.View(), [&self](const ExportName& left, const ExportName& right) noexcept {
            return StringView::CompareBytes(self.Text(left.offset, left.length),
                                            self.Text(right.offset, right.length)) < 0;
        });
    }

    Array<char> text;
    Array<ExportName> names;
    ErrorCode error = ErrorCode::None;
};

// 설정 변수의 Sparks 타입 이름이다(바인딩 d-D4와 같은 대응). Name 등 Sparks가 읽지 못하는 종류는
// 빈 view다.
StringView ExportCVarTypeName(config::ConsoleValueType type) noexcept {
    switch (type) {
    case config::ConsoleValueType::Bool:
        return "bool";
    case config::ConsoleValueType::Int32:
    case config::ConsoleValueType::Int64:
    case config::ConsoleValueType::Enum:
        return "int";
    case config::ConsoleValueType::Float:
    case config::ConsoleValueType::Double:
        return "float";
    case config::ConsoleValueType::String:
        return "string";
    default:
        return {};
    }
}

void ExportCollectCVar(void* context, const config::ConfigVariableInfo& variable) noexcept {
    auto& names = *static_cast<ExportNames*>(context);
    const StringView type = ExportCVarTypeName(variable.type);
    if (names.error == ErrorCode::None && !type.IsEmpty()) {
        static_cast<void>(names.Add(variable.name, StringView(), type));
    }
}

// JsonWriter는 첫 오류를 기억해 그 뒤 호출과 Finish가 모두 그 오류로 실패한다(Core/Text/Json.h).
// 그래서 쓰기 단계의 결과는 Finish 한 곳에서 본다 — 아래 함수들의 Result는 이름 모으기(할당·설정
// 열거) 오류다.
void ExportWrite(Result<void> step) noexcept {
    static_cast<void>(step);
}

void ExportNameArray(JsonWriter& writer, const ExportNames& names) noexcept {
    ExportWrite(writer.BeginArray());
    for (const ExportName& name : names.names) {
        ExportWrite(writer.String(names.Text(name.offset, name.length)));
    }

    ExportWrite(writer.EndArray());
}

Result<void> ExportTags(JsonWriter& writer, const tags::TagDictionary& dictionary,
                        Allocator& allocator) noexcept {
    ExportNames names(allocator);
    for (uint32 tag = 1; tag <= dictionary.Count(); ++tag) {
        if (!names.Add(dictionary.Name(tags::TagId{tag}))) {
            return Result<void>::Failure(names.error);
        }
    }

    ExportNames redirects(allocator);
    for (uint32 at = 0; at < dictionary.RedirectCount(); ++at) {
        const tags::TagRedirectEntry redirect = dictionary.RedirectAt(at);
        if (!redirects.Add(redirect.from, dictionary.Name(redirect.to))) {
            return Result<void>::Failure(redirects.error);
        }
    }

    names.Sort();
    redirects.Sort();
    ExportWrite(writer.Key("tags"));
    ExportWrite(writer.BeginObject());
    ExportWrite(writer.Key("names"));
    ExportNameArray(writer, names);
    ExportWrite(writer.Key("redirects"));
    ExportWrite(writer.BeginArray());
    for (const ExportName& redirect : redirects.names) {
        ExportWrite(writer.BeginObject());
        ExportWrite(writer.Key("from"));
        ExportWrite(writer.String(redirects.Text(redirect.offset, redirect.length)));
        ExportWrite(writer.Key("to"));
        ExportWrite(writer.String(redirects.Text(redirect.targetOffset, redirect.targetLength)));
        ExportWrite(writer.EndObject());
    }

    ExportWrite(writer.EndArray());
    ExportWrite(writer.EndObject());
    return Result<void>::Success();
}

Result<void> ExportActions(JsonWriter& writer, const input::ActionNameDictionary& dictionary,
                           Allocator& allocator) noexcept {
    ExportNames names(allocator);
    for (input::ActionNameIndex action = 1; action <= dictionary.Count(); ++action) {
        if (!names.Add(dictionary.Name(action))) {
            return Result<void>::Failure(names.error);
        }
    }

    names.Sort();
    ExportWrite(writer.Key("actions"));
    ExportWrite(writer.BeginObject());
    ExportWrite(writer.Key("names"));
    ExportNameArray(writer, names);
    ExportWrite(writer.EndObject());
    return Result<void>::Success();
}

Result<void> ExportCVars(JsonWriter& writer, const config::ConfigContext& settings,
                         Allocator& allocator) noexcept {
    ExportNames names(allocator);
    if (auto visited = settings.ForEachVariable(&ExportCollectCVar, &names); !visited) {
        return visited;
    }

    if (names.error != ErrorCode::None) {
        return Result<void>::Failure(names.error);
    }

    names.Sort();
    ExportWrite(writer.Key("cvars"));
    ExportWrite(writer.BeginArray());
    for (const ExportName& name : names.names) {
        ExportWrite(writer.BeginObject());
        ExportWrite(writer.Key("name"));
        ExportWrite(writer.String(names.Text(name.offset, name.length)));
        ExportWrite(writer.Key("type"));
        ExportWrite(writer.String(name.type));
        ExportWrite(writer.EndObject());
    }

    ExportWrite(writer.EndArray());
    return Result<void>::Success();
}

// 대표 타입의 schema 이름이다. 노출 표에 없으면 빈 view다.
StringView ExportAssetTypeName(Span<const SparksDictionaryAssetType> types, TypeId type) noexcept {
    for (const SparksDictionaryAssetType& entry : types) {
        if (entry.id == type) {
            return entry.name;
        }
    }

    return {};
}

Result<void> ExportAssets(JsonWriter& writer, const SparksDictionaryAssets& assets,
                          Allocator& allocator) noexcept {
    ExportNames names(allocator);
    for (const CookedManifestEntry& entry : assets.manifest->entries) {
        const StringView path = entry.pathHint.View();
        const StringView type = ExportAssetTypeName(assets.types, entry.type);
        if (path.IsEmpty() || type.IsEmpty()) {
            continue; // 경로 없는 에셋·노출되지 않은 타입(c5-D5)
        }

        if (!names.Add(path, StringView(), type)) {
            return Result<void>::Failure(names.error);
        }
    }

    names.Sort();
    ExportWrite(writer.Key("assets"));
    ExportWrite(writer.BeginArray());
    for (const ExportName& name : names.names) {
        ExportWrite(writer.BeginObject());
        ExportWrite(writer.Key("path"));
        ExportWrite(writer.String(names.Text(name.offset, name.length)));
        ExportWrite(writer.Key("type"));
        ExportWrite(writer.String(name.type));
        ExportWrite(writer.EndObject());
    }

    ExportWrite(writer.EndArray());
    return Result<void>::Success();
}

} // namespace

Result<void> WriteSparksDictionary(const SparksDictionarySources& sources,
                                   StringBuilderBase& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    JsonWriter writer(out);
    ExportWrite(writer.BeginObject());
    ExportWrite(writer.Key("format"));
    ExportWrite(writer.Int64(ExportedDictionaryFormat));
    if (sources.tags != nullptr) {
        if (auto exported = ExportTags(writer, *sources.tags, allocator); !exported) {
            return exported;
        }
    }

    if (sources.actions != nullptr) {
        if (auto exported = ExportActions(writer, *sources.actions, allocator); !exported) {
            return exported;
        }
    }

    if (sources.settings != nullptr) {
        if (auto exported = ExportCVars(writer, *sources.settings, allocator); !exported) {
            return exported;
        }
    }

    if (sources.assets.manifest != nullptr) {
        if (auto exported = ExportAssets(writer, sources.assets, allocator); !exported) {
            return exported;
        }
    }

    ExportWrite(writer.EndObject());
    return writer.Finish();
}

Result<SparksDictionaryExportOutcome>
ExportSparksDictionary(platform::FileSystem& files, Allocator& allocator, StringView directory,
                       StringView fileName, const SparksDictionarySources& sources) noexcept {
    using Out = Result<SparksDictionaryExportOutcome>;
    StringBuilder<> text(allocator);
    if (auto written = WriteSparksDictionary(sources, text); !written) {
        return Out::Failure(written.Error());
    }

    // 같은 byte면 다시 쓰지 않는다(크기가 다르면 CapacityExceeded로 다른 것으로 본다).
    auto path = Path::Combine(allocator, directory, fileName);
    if (!path) {
        return Out::Failure(path.Error());
    }

    Array<uint8> existing(allocator);
    bool existed = false;
    auto read = ReadWholeFile(files, path.Value().View(), text.ByteCount(), existing, existed);
    if (!read && read.Error() != ErrorCode::CapacityExceeded) {
        return Out::Failure(read.Error());
    }

    if (read && existed && existing.Size() == text.ByteCount() &&
        (existing.IsEmpty() || StringView(reinterpret_cast<const char*>(existing.Data()),
                                          existing.Size()) == text.View())) {
        return Out::Success(SparksDictionaryExportOutcome{});
    }

    auto replaced = WriteFileAtomically(
        files, allocator, directory, fileName,
        Span<const uint8>(reinterpret_cast<const uint8*>(text.View().Data()), text.ByteCount()));
    if (!replaced) {
        return Out::Failure(replaced.Error());
    }

    SparksDictionaryExportOutcome outcome;
    outcome.written = true;
    outcome.notDurable = replaced.Value().notDurable;
    return Out::Success(outcome);
}

} // namespace rocks::sparks
