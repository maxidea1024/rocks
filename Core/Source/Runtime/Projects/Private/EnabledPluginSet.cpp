#include <Projects/EnabledPluginSet.h>

#include "DescriptorReader.h"
#include "ProjectsAllocator.h"

#include <Core/Algorithms.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Projects/DescriptorValues.h>

namespace rocks {

namespace {

// 오류 문장 조각 칸 크기다.
constexpr usize LabelTextBytes = 160;
constexpr usize ConditionTextBytes = 192;
constexpr usize ContextTextBytes = 64;
constexpr usize AdviceTextBytes = 256;
constexpr usize NameListBytes = 128;

// 참조 선택 상태다(choice_).
constexpr int8 NoChoice = -1;
constexpr int8 ChoseOff = 0;
constexpr int8 ChoseOn = 1;

// 깊이 우선 방문 상태다(state_).
constexpr uint8 NotVisited = 0;
constexpr uint8 Visiting = 1;
constexpr uint8 Visited = 2;

StringView TargetTypeName(DescriptorTargetType type) noexcept {
    return DescriptorTargetTypeNames[static_cast<usize>(type)];
}

StringView PlatformName(DescriptorPlatform platform) noexcept {
    return DescriptorPlatformNames[static_cast<usize>(platform)];
}

// C# PluginContext.ToString과 같은 "<타깃> <플랫폼> <구성>"이다.
StringView ContextText(const PluginResolveContext& context, Span<char> out) noexcept {
    FixedStringBuilder text{out};
    (void)text.TryAppendFormat(
        "{} {} {}", TargetTypeName(context.targetType), PlatformName(context.platform),
        DescriptorConfigurationNames[static_cast<usize>(context.configuration)]);
    return text.View();
}

// C# PluginReference.ConditionText와 같은 "targets [A], platforms [B]"다(값은 enum 순서).
StringView ConditionText(const PluginReference& reference, Span<char> out) noexcept {
    FixedStringBuilder text{out};
    bool first = true;
    auto append = [&](StringView key, DescriptorValueSet set,
                      Span<const StringView> names) noexcept {
        if (!set.listed) {
            return;
        }

        char list[NameListBytes];
        (void)text.TryAppendFormat("{}{} [{}]", first ? StringView() : StringView(", "), key,
                                   detail::JoinSetNames(set, names, Span<char>(list)));
        first = false;
    };
    append("targets", reference.targets, Span<const StringView>(DescriptorTargetTypeNames));
    append("platforms", reference.platforms, Span<const StringView>(DescriptorPlatformNames));
    append("configurations", reference.configurations,
           Span<const StringView>(DescriptorConfigurationNames));
    return text.View();
}

} // namespace

// TryResolve 한 번의 상태다(C# PluginCatalog.ResolveEnabled의 지역 상태와 같다).
class PluginResolution final {
public:
    PluginResolution(EnabledPluginSet& set, const PluginResolveContext& context,
                     const ProjectDescriptor& project, const PluginCatalog& catalog) noexcept
        : set_(set), context_(context), project_(project), catalog_(catalog),
          references_(detail::ProjectsAllocator()), choice_(detail::ProjectsAllocator()),
          offByCondition_(detail::ProjectsAllocator()), state_(detail::ProjectsAllocator()) {
    }

    ErrorCode Code() const noexcept {
        return code_;
    }

    bool Run(StringView targetName, Span<const PluginReference> targetPlugins) noexcept {
        return CheckTargetReferences(targetName, targetPlugins) && CheckTargetPlatform() &&
               Combine(targetName, targetPlugins) && Choose() && Enable() && Include();
    }

private:
    template <typename... Args>
    bool Fail(ErrorCode code, StringView format, const Args&... args) noexcept {
        FixedStringBuilder message{Span<char>(set_.error_, EnabledPluginSet::ErrorTextBytes - 1)};
        (void)message.TryAppendFormat(format, args...);
        set_.error_[message.ByteCount()] = '\0';
        code_ = code;
        return false;
    }

    template <typename... Args>
    bool Corrupt(StringView format, const Args&... args) noexcept {
        return Fail(ErrorCode::CorruptData, format, args...);
    }

    bool OutOfMemory() noexcept {
        return Fail(ErrorCode::OutOfMemory, "Out of memory while resolving project plugins");
    }

    bool Supported(usize plugin) const noexcept {
        return catalog_.At(plugin).Platforms().Contains(context_.platform);
    }

    // C# TargetPluginReferences.Validate·DescriptorReader.RequireTargetPlatforms다.
    bool CheckTargetReferences(StringView targetName,
                               Span<const PluginReference> targetPlugins) noexcept {
        const DescriptorValueSet platforms = project_.TargetPlatforms();
        for (usize index = 0; index < targetPlugins.Size(); ++index) {
            const PluginReference& reference = targetPlugins[index];
            if (!detail::IsDescriptorIdentifier(reference.name)) {
                return Corrupt("target '{}' plugin reference '{}' is not a valid name (letters, "
                               "digits, '_', max 64).",
                               targetName, reference.name);
            }

            for (usize earlier = 0; earlier < index; ++earlier) {
                if (EqualsIgnoringAsciiCase(targetPlugins[earlier].name, reference.name)) {
                    return Corrupt("target '{}' references plugin '{}' more than once.", targetName,
                                   reference.name);
                }
            }

            if (reference.HasConditions() && !reference.enabled) {
                return Corrupt("target '{}' plugin reference '{}' has conditions but \"enabled\": "
                               "false; conditions apply only to enabled references.",
                               targetName, reference.name);
            }
        }

        for (const PluginReference& reference : targetPlugins) {
            if (platforms.listed && reference.platforms.listed &&
                (reference.platforms.bits & ~platforms.bits) != 0) {
                char list[NameListBytes];
                return Corrupt("{}: target '{}' plugin reference '{}' lists a platform outside "
                               "targetPlatforms ({}).",
                               project_.FilePath(), targetName, reference.name,
                               detail::JoinSetNames(platforms,
                                                    Span<const StringView>(DescriptorPlatformNames),
                                                    Span<char>(list)));
            }
        }

        return true;
    }

    // C# DescriptorModuleSet.Resolve의 첫 검사다.
    bool CheckTargetPlatform() noexcept {
        const DescriptorValueSet platforms = project_.TargetPlatforms();
        if (context_.hostTool || platforms.Contains(context_.platform)) {
            return true;
        }

        char list[NameListBytes];
        return Corrupt("{}: the project does not target {} (targetPlatforms: {}).",
                       project_.FilePath(), PlatformName(context_.platform),
                       detail::JoinSetNames(platforms,
                                            Span<const StringView>(DescriptorPlatformNames),
                                            Span<char>(list)));
    }

    // 타깃 참조, 그 뒤 이름이 다른 프로젝트 참조다(C# TargetPluginReferences.Combine).
    bool Combine(StringView targetName, Span<const PluginReference> targetPlugins) noexcept {
        FixedStringBuilder label{Span<char>(label_)};
        if (targetPlugins.Size() == 0) {
            (void)label.TryAppend("project");
        } else {
            (void)label.TryAppendFormat("target '{}' or project", targetName);
        }

        labelBytes_ = label.ByteCount();
        if (!references_.TryReserve(targetPlugins.Size() + project_.PluginCount())) {
            return OutOfMemory();
        }

        for (const PluginReference& reference : targetPlugins) {
            (void)references_.TryPushBack(reference);
        }

        for (usize index = 0; index < project_.PluginCount(); ++index) {
            const PluginReference& reference = project_.Plugin(index);
            bool overridden = false;
            for (const PluginReference& target : targetPlugins) {
                overridden = overridden || target.name == reference.name;
            }

            if (!overridden) {
                (void)references_.TryPushBack(reference);
            }
        }

        return true;
    }

    StringView Label() const noexcept {
        return StringView(label_, labelBytes_);
    }

    // 참조의 선택을 적는다(모르는 플러그인·중복은 오류).
    bool Choose() noexcept {
        const usize count = catalog_.Count();
        if (!choice_.TryResize(count) || !offByCondition_.TryResize(count) ||
            !state_.TryResize(count)) {
            return OutOfMemory();
        }

        for (usize index = 0; index < count; ++index) {
            choice_[index] = NoChoice;
            offByCondition_[index] = nullptr;
            state_[index] = NotVisited;
        }

        for (const PluginReference& reference : references_) {
            const usize plugin = catalog_.Find(reference.name);
            if (plugin == IndexNone) {
                return Corrupt("{}: {} references unknown plugin '{}'.", project_.FilePath(),
                               Label(), reference.name);
            }

            if (choice_[plugin] != NoChoice) {
                return Corrupt("{}: {} references plugin '{}' more than once.", project_.FilePath(),
                               Label(), reference.name);
            }

            const bool matches = reference.Matches(context_);
            choice_[plugin] = reference.enabled && matches ? ChoseOn : ChoseOff;
            if (reference.enabled && !matches) {
                offByCondition_[plugin] = &reference;
            }
        }

        return true;
    }

    // 1) 처음 켤 플러그인, 2) 의존을 따라 깊이 우선으로 켠다(이름 순 — catalog가 이름 순이다).
    bool Enable() noexcept {
        const bool applyDefaults = context_.targetType != DescriptorTargetType::Program;
        Array<bool> initial(detail::ProjectsAllocator());
        if (!initial.TryResize(catalog_.Count())) {
            return OutOfMemory();
        }

        for (usize index = 0; index < catalog_.Count(); ++index) {
            const PluginDescriptor& plugin = catalog_.At(index);
            const bool explicitly = choice_[index] != NoChoice;
            const bool on =
                explicitly ? choice_[index] == ChoseOn : applyDefaults && plugin.EnabledByDefault();
            initial[index] = false;
            if (on && !Supported(index)) {
                if (!explicitly || context_.hostTool) {
                    // 기본 활성으로만 켜질 플러그인은 지원하지 않는 플랫폼에서 조용히 뺀다.
                    // 호스트 도구는 출시 플랫폼 전용 플러그인을 명시해 켰어도 뺀다.
                    continue;
                }

                return Corrupt("{}: {} enables plugin '{}', which does not support {} (platforms "
                               "in {}); add a platforms condition to the reference.",
                               project_.FilePath(), Label(), plugin.Name(),
                               PlatformName(context_.platform), plugin.FilePath());
            }

            initial[index] = on;
        }

        for (usize index = 0; index < catalog_.Count(); ++index) {
            if (initial[index] && !Visit(index, IndexNone)) {
                return false;
            }
        }

        return true;
    }

    bool Visit(usize index, usize requiredBy) noexcept {
        const PluginDescriptor& plugin = catalog_.At(index);
        // 호스트 도구: 다른 플랫폼에서만 켜는 의존은 이 호스트에 없는 것이 맞다.
        if (context_.hostTool && requiredBy != IndexNone &&
            (offByCondition_[index] != nullptr || !Supported(index))) {
            return true;
        }

        if (requiredBy != IndexNone && choice_[index] == ChoseOff) {
            const StringView requirer = catalog_.At(requiredBy).Name();
            if (const PluginReference* conditioned = offByCondition_[index]) {
                char condition[ConditionTextBytes];
                char context[ContextTextBytes];
                char advice[AdviceTextBytes];
                FixedStringBuilder adviceText{Span<char>(advice)};
                if (choice_[requiredBy] != NoChoice) {
                    (void)adviceText.TryAppendFormat(
                        "give the reference that enables '{}' the same conditions.", requirer);
                } else {
                    (void)adviceText.TryAppendFormat(
                        "'{}' is enabled by default or as a dependency, so add a reference for it "
                        "with the same conditions.",
                        requirer);
                }

                return Corrupt("{}: plugin '{}' requires '{}', but the {} enables '{}' only for "
                               "{} (this build: {}); {}",
                               project_.FilePath(), requirer, plugin.Name(), Label(), plugin.Name(),
                               ConditionText(*conditioned, Span<char>(condition)),
                               ContextText(context_, Span<char>(context)), adviceText.View());
            }

            return Corrupt("{}: plugin '{}' requires '{}', but the {} disables it.",
                           project_.FilePath(), requirer, plugin.Name(), Label());
        }

        if (requiredBy != IndexNone && !Supported(index)) {
            return Corrupt("{}: plugin '{}' requires '{}', which does not support {}.",
                           plugin.FilePath(), catalog_.At(requiredBy).Name(), plugin.Name(),
                           PlatformName(context_.platform));
        }

        if (state_[index] == Visiting) {
            return Corrupt("{}: plugin dependency cycle reaches '{}'.", plugin.FilePath(),
                           plugin.Name());
        }

        if (state_[index] == Visited) {
            return true;
        }

        state_[index] = Visiting;
        // 의존은 이름 순으로 방문한다(C#과 같은 결과 순서).
        Array<usize> dependencies(detail::ProjectsAllocator());
        if (!dependencies.TryReserve(plugin.DependencyCount())) {
            return OutOfMemory();
        }

        for (usize dependency = 0; dependency < plugin.DependencyCount(); ++dependency) {
            (void)dependencies.TryPushBack(dependency);
        }

        algo::Sort(dependencies.View(), [&plugin](usize left, usize right) noexcept {
            return StringView::CompareBytes(plugin.Dependency(left).name,
                                            plugin.Dependency(right).name) < 0;
        });
        for (const usize dependency : dependencies) {
            const StringView name = plugin.Dependency(dependency).name;
            const usize target = catalog_.Find(name);
            if (target == IndexNone) {
                return Corrupt("{}: plugin '{}' depends on unknown plugin '{}'.", plugin.FilePath(),
                               plugin.Name(), name);
            }

            // 실행 중에 꺼질 수 있는 게임 기능에 늘 켜진 플러그인이 기댈 수 없다.
            if (!plugin.IsGameFeature() && catalog_.At(target).IsGameFeature()) {
                return Corrupt("{}: plugin '{}' depends on game feature '{}', but it is not a game "
                               "feature itself; only a game feature can depend on a game feature.",
                               plugin.FilePath(), plugin.Name(), name);
            }

            if (!Visit(target, index)) {
                return false;
            }
        }

        state_[index] = Visited;
        return set_.order_.TryPushBack(index) ? true : OutOfMemory();
    }

    bool Include() noexcept {
        if (!set_.included_.TryResize(set_.order_.Size())) {
            return OutOfMemory();
        }

        for (usize index = 0; index < set_.order_.Size(); ++index) {
            const PluginDescriptor& plugin = catalog_.At(set_.order_[index]);
            bool included = false;
            for (usize module = 0; module < plugin.ModuleCount(); ++module) {
                included =
                    included || EnabledPluginSet::IncludesModule(plugin.Module(module), context_);
            }

            set_.included_[index] = included;
        }

        return true;
    }

    EnabledPluginSet& set_;
    const PluginResolveContext& context_;
    const ProjectDescriptor& project_;
    const PluginCatalog& catalog_;
    Array<PluginReference> references_;
    Array<int8> choice_;
    Array<const PluginReference*> offByCondition_;
    Array<uint8> state_;
    char label_[LabelTextBytes]{};
    usize labelBytes_ = 0;
    ErrorCode code_ = ErrorCode::None;
};

EnabledPluginSet::EnabledPluginSet() noexcept
    : order_(detail::ProjectsAllocator()), included_(detail::ProjectsAllocator()) {
}

EnabledPluginSet::~EnabledPluginSet() noexcept = default;

void EnabledPluginSet::Clear() noexcept {
    catalog_ = nullptr;
    order_.Clear();
    included_.Clear();
}

usize EnabledPluginSet::CatalogIndex(usize index) const noexcept {
    if (index >= order_.Size()) {
        platform::Fatal("EnabledPluginSet::CatalogIndex index out of range");
    }

    return order_[index];
}

const PluginDescriptor& EnabledPluginSet::At(usize index) const noexcept {
    return catalog_->At(CatalogIndex(index));
}

bool EnabledPluginSet::HasIncludedModules(usize index) const noexcept {
    if (index >= included_.Size()) {
        platform::Fatal("EnabledPluginSet::HasIncludedModules index out of range");
    }

    return included_[index];
}

bool EnabledPluginSet::IncludesModule(const ModuleDescriptor& module,
                                      const PluginResolveContext& context) noexcept {
    const DescriptorTargetType target = context.targetType;
    const bool shipping = target == DescriptorTargetType::Game ||
                          target == DescriptorTargetType::Client ||
                          target == DescriptorTargetType::Server;
    bool typeAllowed = true;
    switch (module.type) {
    case DescriptorModuleType::Runtime:
        break;
    case DescriptorModuleType::Developer:
        typeAllowed = !(shipping && context.configuration == DescriptorConfiguration::Release);
        break;
    case DescriptorModuleType::Editor:
        typeAllowed = target == DescriptorTargetType::Editor;
        break;
    case DescriptorModuleType::ServerOnly:
        typeAllowed = target != DescriptorTargetType::Client;
        break;
    case DescriptorModuleType::ClientOnly:
        typeAllowed = target != DescriptorTargetType::Server;
        break;
    case DescriptorModuleType::UncookedOnly:
        typeAllowed = target == DescriptorTargetType::Editor;
        break;
    }

    // 에디터 데이터는 Editor 타깃에만 있다(CompileWithEditor Program은 이 문맥이 나타내지 않는다).
    const bool editorDataAllowed =
        !module.requiresEditorData || target == DescriptorTargetType::Editor;
    return typeAllowed && editorDataAllowed && module.platforms.Contains(context.platform);
}

Result<void>
EnabledPluginSet::AppendDisabledEnginePlugins(Array<const PluginDescriptor*>& out) const noexcept {
    if (catalog_ == nullptr) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < catalog_->Count(); ++index) {
        bool enabled = false;
        for (const usize on : order_) {
            enabled = enabled || on == index;
        }

        if (enabled || catalog_->OriginAt(index) != PluginOrigin::Engine) {
            continue;
        }

        const PluginDescriptor& plugin = catalog_->At(index);
        if (plugin.ModuleCount() == 0) {
            continue;
        }

        if (auto added = out.TryPushBack(&plugin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

StringView EnabledPluginSet::DescribeDifference(Span<const StringView> built, PluginDifference mode,
                                                Span<char> out) const noexcept {
    Allocator& allocator = detail::ProjectsAllocator();
    Array<StringView> onlyBuild(allocator);
    Array<StringView> onlyDescriptors(allocator);
    FixedStringBuilder text{out};
    auto byBytes = [](StringView left, StringView right) noexcept {
        return StringView::CompareBytes(left, right) < 0;
    };
    bool stored = true;
    for (usize index = 0; index < order_.Size(); ++index) {
        if (!included_[index]) {
            continue;
        }

        const StringView name = At(index).Name();
        bool listed = false;
        for (const StringView entry : built) {
            listed = listed || entry == name;
        }

        stored = stored && (listed || onlyDescriptors.TryPushBack(name));
    }

    if (mode == PluginDifference::Exact) {
        for (const StringView entry : built) {
            bool resolved = false;
            for (usize index = 0; index < order_.Size(); ++index) {
                resolved = resolved || (included_[index] && At(index).Name() == entry);
            }

            stored = stored && (resolved || onlyBuild.TryPushBack(entry));
        }
    }

    if (!stored) {
        (void)text.TryAppend("Out of memory while comparing project plugins with the build");
        return text.View();
    }

    if (onlyBuild.IsEmpty() && onlyDescriptors.IsEmpty()) {
        return StringView();
    }

    algo::Sort(onlyBuild.View(), byBytes);
    algo::Sort(onlyDescriptors.View(), byBytes);
    char buildList[NameListBytes * 2];
    char descriptorList[NameListBytes * 2];
    const StringView buildNames = detail::JoinNames(
        Span<const StringView>(onlyBuild.Data(), onlyBuild.Size()), Span<char>(buildList));
    const StringView descriptorNames =
        detail::JoinNames(Span<const StringView>(onlyDescriptors.Data(), onlyDescriptors.Size()),
                          Span<char>(descriptorList));
    (void)text.TryAppend("Project plugins differ from the build (");
    if (!onlyBuild.IsEmpty()) {
        (void)text.TryAppendFormat("only in the build: {}", buildNames);
    }

    if (!onlyDescriptors.IsEmpty()) {
        (void)text.TryAppendFormat("{}only in the descriptors: {}",
                                   onlyBuild.IsEmpty() ? StringView() : StringView("; "),
                                   descriptorNames);
    }

    (void)text.TryAppend("); rebuild the project");
    return text.View();
}

StringView EnabledPluginSet::ErrorText() const noexcept {
    return StringView(error_);
}

Result<void> EnabledPluginSet::TryResolve(const PluginResolveContext& context,
                                          StringView targetName,
                                          Span<const PluginReference> targetPlugins,
                                          const ProjectDescriptor& project,
                                          const PluginCatalog& catalog) noexcept {
    Clear();
    error_[0] = '\0';
    catalog_ = &catalog;
    PluginResolution resolution(*this, context, project, catalog);
    if (!resolution.Run(targetName, targetPlugins)) {
        Clear();
        return Result<void>::Failure(resolution.Code());
    }

    return Result<void>::Success();
}

} // namespace rocks
