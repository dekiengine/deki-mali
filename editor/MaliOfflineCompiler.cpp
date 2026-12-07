// Editor-only translation unit (a firmware build compiles nothing from it).
#ifdef DEKI_EDITOR

// What a shader costs on a Mali GPU, from Arm's Mali Offline Compiler
// (malioc), for deki-rendering's .shader Inspector and shader_cost tool
// (deki-rendering/editor/ShaderCost.h).
//
// malioc comes with Arm Performance Studio, free from Arm. Its licence lets
// no one ship it, so Deki finds the user's own: where the
// mali_offline_compiler tool was told it is, on the PATH, or where Arm's
// installer puts it.

#include "deki-rendering/editor/ShaderCost.h"

#include <deki-editor/CliTool.h>
#include <deki-editor/EditorRegistry.h>
#include <deki-editor/EditorSettings.h>
#include <deki-editor/Localization.h>
#include <deki-editor/ShellCommand.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace DekiMali
{
namespace
{

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

constexpr const char* kPathSetting = "Mali.OfflineCompiler";

#ifdef _WIN32
constexpr const char* kExecutable = "malioc.exe";
constexpr char kPathSeparator = ';';
#else
constexpr const char* kExecutable = "malioc";
constexpr char kPathSeparator = ':';
#endif

bool IsFile(const fs::path& path)
{
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

/// `text` quoted for the shell: it holds only paths and GPU names, never a
/// quote of its own.
std::string Quoted(const std::string& text)
{
    return "\"" + text + "\"";
}

/// Whether `name` is a GPU name to put on a command line: letters, digits,
/// spaces and dashes, as malioc names its cores.
bool IsSafeGpuName(const std::string& name)
{
    if (name.empty() || name.size() > 64)
    {
        return false;
    }
    for (char c : name)
    {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != ' ')
        {
            return false;
        }
    }
    return true;
}

/// Each Arm Performance Studio found under `root`, newest first, as the
/// malioc in it.
void FindUnder(const fs::path& root, std::vector<fs::path>& found)
{
    std::error_code ec;
    if (!fs::is_directory(root, ec))
    {
        return;
    }
    std::vector<fs::path> studios;
    for (const fs::directory_entry& entry : fs::directory_iterator(root, ec))
    {
        const std::string name = entry.path().filename().string();
        if (name.find("Performance Studio") != std::string::npos ||
            name.find("Performance_Studio") != std::string::npos || name.find("Mobile Studio") != std::string::npos)
        {
            studios.push_back(entry.path());
        }
    }
    // "Arm Performance Studio 2026.5" after "... 2026.4": the newest first.
    std::sort(studios.begin(), studios.end(), [](const fs::path& a, const fs::path& b) { return a > b; });
    for (const fs::path& studio : studios)
    {
        const fs::path malioc = studio / "mali_offline_compiler" / kExecutable;
        if (IsFile(malioc))
        {
            found.push_back(malioc);
        }
    }
}

/// Where malioc may be, the likeliest first.
std::vector<fs::path> Candidates()
{
    std::vector<fs::path> found;
    const std::string chosen = DekiEditor::EditorSettings::GetString(kPathSetting, "");
    if (!chosen.empty() && IsFile(chosen))
    {
        found.push_back(chosen);
    }
    if (const char* path = std::getenv("PATH"))
    {
        std::string dirs = path;
        size_t start = 0;
        while (start <= dirs.size())
        {
            const size_t end = std::min(dirs.find(kPathSeparator, start), dirs.size());
            const std::string dir = dirs.substr(start, end - start);
            if (!dir.empty() && IsFile(fs::path(dir) / kExecutable))
            {
                found.push_back(fs::path(dir) / kExecutable);
            }
            start = end + 1;
        }
    }
#ifdef _WIN32
    for (const char* variable : { "ProgramFiles", "ProgramW6432", "LOCALAPPDATA" })
    {
        if (const char* root = std::getenv(variable))
        {
            FindUnder(fs::path(root) / "Arm", found);
            FindUnder(fs::path(root) / "Programs" / "Arm", found);
        }
    }
#else
    FindUnder("/opt/arm", found);
    FindUnder("/Applications", found);
    if (const char* home = std::getenv("HOME"))
    {
        FindUnder(home, found);
    }
#endif
    return found;
}

/// Runs malioc with `arguments` and gives what it wrote. False when it did
/// not run.
bool RunMalioc(const fs::path& malioc, const std::string& arguments, std::string& output)
{
    output.clear();
    const int code = DekiEditor::RunShellCommand(Quoted(malioc.string()) + " " + arguments, "",
                                                 [&output](const std::string& line) { output += line + "\n"; });
    // It exits 1 for a shader that does not compile, with a report all the same.
    return code == 0 || (code == 1 && !output.empty());
}

/// The first number of `path` ("shortest_path_cycles") in the unit that
/// bounds it, and that unit; below 0 when malioc gives none.
float BoundCycles(const json& performance, const char* path, std::string* bound = nullptr)
{
    const json& cycles = performance.value(path, json::object());
    const json& counts = cycles.value("cycle_count", json::array());
    const json& bounds = cycles.value("bound_pipelines", json::array());
    const json& pipelines = performance.value("pipelines", json::array());
    if (bounds.empty() || !bounds[0].is_string())
    {
        return -1.0f;
    }
    for (size_t i = 0; i < pipelines.size() && i < counts.size(); ++i)
    {
        if (pipelines[i] == bounds[0] && counts[i].is_number())
        {
            if (bound)
            {
                *bound = bounds[0].get<std::string>();
            }
            return counts[i].get<float>();
        }
    }
    return -1.0f;
}

/// What malioc's report (schema "performance" or "error") says of one stage.
DekiRendering::ShaderStageCost ReadReport(const std::string& text)
{
    DekiRendering::ShaderStageCost stage;
    const json report = json::parse(text, nullptr, false);
    if (!report.is_object() || !report.contains("shaders") || report["shaders"].empty())
    {
        stage.error = "malioc gave no report: " + text.substr(0, 300);
        return stage;
    }
    const json& shader = report["shaders"][0];
    if (report.value("schema", json::object()).value("name", "") == "error")
    {
        for (const json& message : shader.value("errors", json::array()))
        {
            stage.error += (stage.error.empty() ? "" : "\n") + message.get<std::string>();
        }
        stage.error = "malioc does not compile it: " + stage.error;
        return stage;
    }
    // The units by their own names, as malioc shows them.
    std::vector<std::pair<std::string, std::string>> names;
    for (const json& pipeline : shader.value("hardware", json::object()).value("pipelines", json::array()))
    {
        std::string display = pipeline.value("display_name", "");
        std::transform(display.begin(), display.end(), display.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        names.emplace_back(pipeline.value("name", ""), display);
    }
    auto displayName = [&names](const std::string& name)
    {
        for (const auto& known : names)
        {
            if (known.first == name)
            {
                return known.second;
            }
        }
        return name;
    };

    for (const json& variant : shader.value("variants", json::array()))
    {
        DekiRendering::ShaderPartCost part;
        part.name = variant.value("name", "");
        const json& performance = variant.value("performance", json::object());
        part.shortest = BoundCycles(performance, "shortest_path_cycles");
        part.longest = BoundCycles(performance, "longest_path_cycles");
        part.total = BoundCycles(performance, "total_cycles", &part.bound);
        part.bound = displayName(part.bound);
        const json& pipelines = performance.value("pipelines", json::array());
        const json& totals = performance.value("total_cycles", json::object()).value("cycle_count", json::array());
        for (size_t i = 0; i < pipelines.size() && i < totals.size(); ++i)
        {
            if (totals[i].is_number())
            {
                part.units.emplace_back(displayName(pipelines[i].get<std::string>()), totals[i].get<float>());
            }
        }
        for (const json& property : variant.value("properties", json::array()))
        {
            const std::string name = property.value("name", "");
            const json& value = property.value("value", json());
            if (!value.is_number())
            {
                continue;
            }
            if (name == "work_registers_used")
            {
                part.registers = value.get<int>();
            }
            else if (name == "thread_occupancy")
            {
                part.occupancy = value.get<int>();
            }
            else if (name == "stack_spill_bytes")
            {
                part.spilledBytes = value.get<int>();
            }
            else if (name == "fp16_arithmetic")
            {
                part.halfPrecision = value.get<int>();
            }
        }
        stage.parts.push_back(std::move(part));
    }
    for (const json& note : shader.value("notes", json::array()))
    {
        if (note.is_string())
        {
            stage.notes.push_back(note.get<std::string>());
        }
    }
    stage.measured = !stage.parts.empty();
    if (!stage.measured)
    {
        stage.error = "malioc gave no figures";
    }
    return stage;
}

class MaliOfflineCompiler : public DekiRendering::ShaderCostSource
{
public:
    const char* Name() const override { return "Mali Offline Compiler"; }

    std::vector<std::string> Gpus() override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        Search();
        return m_Gpus;
    }

    std::string Missing() override
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        Search();
        if (!m_Malioc.empty())
        {
            return "";
        }
        return std::string(DekiEditor::Tr("Shaders are measured on Mali GPUs by Arm's Mali Offline Compiler "
                                          "(malioc), part of Arm Performance Studio, free from developer.arm.com. "
                                          "Deki looks for it where the mali_offline_compiler tool was told it is, "
                                          "on the PATH, and where Arm's installer puts it.")) +
               (m_Problem.empty() ? std::string() : "\n" + m_Problem);
    }

    DekiRendering::ShaderStageCost Measure(const std::string& gpu, bool fragment, const std::string& glslEs) override
    {
        DekiRendering::ShaderStageCost stage;
        fs::path malioc;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            Search();
            malioc = m_Malioc;
        }
        if (malioc.empty() || !IsSafeGpuName(gpu))
        {
            stage.error = malioc.empty() ? "malioc is not found" : "not a GPU name: " + gpu;
            return stage;
        }
        // malioc tells the stage by the file's extension.
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec) / "deki-mali";
        fs::create_directories(dir, ec);
        const fs::path file = dir / ("shader" + std::to_string(++m_Files) + (fragment ? ".frag" : ".vert"));
        {
            std::ofstream out(file, std::ios::binary);
            out << glslEs;
            if (!out)
            {
                stage.error = "cannot write " + file.string();
                return stage;
            }
        }
        std::string output;
        const bool ran = RunMalioc(malioc, "--format json --core " + Quoted(gpu) + " " + Quoted(file.string()), output);
        fs::remove(file, ec);
        if (!ran)
        {
            stage.error = "malioc did not run: " + output.substr(0, 300);
            return stage;
        }
        return ReadReport(output);
    }

    /// Looks for malioc again at once, as the tool that sets its path asks.
    void Forget()
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_SearchedAt = {};
        m_Malioc.clear();
    }

    /// Where malioc is, its version line, and the GPUs, for the tool.
    json Describe()
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        Search();
        return json{
            { "path", m_Malioc.string() }, { "version", m_Version }, { "gpus", m_Gpus }, { "problem", m_Problem }
        };
    }

private:
    /// Finds malioc and the GPUs it knows, unless it was found, or looked
    /// for in the last few seconds. Holds m_Mutex.
    void Search()
    {
        const std::string chosen = DekiEditor::EditorSettings::GetString(kPathSetting, "");
        if (!m_Malioc.empty() && chosen == m_Chosen)
        {
            return;
        }
        const Clock::time_point now = Clock::now();
        if (m_Malioc.empty() && chosen == m_Chosen && m_SearchedAt != Clock::time_point{} &&
            now - m_SearchedAt < std::chrono::seconds(5))
        {
            return;
        }
        m_Chosen = chosen;
        m_SearchedAt = now;
        m_Malioc.clear();
        m_Gpus.clear();
        m_Version.clear();
        m_Problem.clear();
        for (const fs::path& candidate : Candidates())
        {
            std::string output;
            if (!RunMalioc(candidate, "--list --format json", output))
            {
                m_Problem = candidate.string() + " does not run";
                continue;
            }
            // value() throws on what is not an object, and this runs off the
            // main thread when measuring: a malioc that prints anything else
            // is one that lists no GPU, not one that ends the editor.
            const json list = json::parse(output, nullptr, false);
            if (!list.is_object() || !list.contains("cores") || !list["cores"].is_array())
            {
                m_Problem = candidate.string() + " lists no GPU";
                continue;
            }
            for (const json& core : list["cores"])
            {
                if (!core.is_object())
                {
                    continue;
                }
                const json& apis = core.value("apis", json::array());
                if (std::find(apis.begin(), apis.end(), "OpenGL ES") != apis.end())
                {
                    m_Gpus.push_back(core.value("core", ""));
                }
            }
            if (m_Gpus.empty())
            {
                m_Problem = candidate.string() + " lists no GPU";
                continue;
            }
            m_Malioc = candidate;
            RunMalioc(candidate, "--version", output);
            m_Version = output.substr(0, output.find('\n'));
            m_Problem.clear();
            return;
        }
    }

    std::mutex m_Mutex;
    fs::path m_Malioc;
    std::string m_Chosen;
    std::string m_Version;
    std::string m_Problem;
    std::vector<std::string> m_Gpus;
    Clock::time_point m_SearchedAt{};
    std::atomic<unsigned> m_Files{ 0 };
};

// Added as the package loads; removed before it unloads, so nothing calls
// into a package that is gone.
struct MaliOfflineCompilerRegistrar
{
    MaliOfflineCompiler source;

    MaliOfflineCompilerRegistrar() { DekiRendering::AddShaderCostSource(&source); }
    ~MaliOfflineCompilerRegistrar() { DekiRendering::RemoveShaderCostSource(&source); }
};

MaliOfflineCompilerRegistrar s_MaliOfflineCompiler;

class MaliOfflineCompilerTool : public DekiEditor::CliTool
{
public:
    const char* GetToolName() const override { return "mali_offline_compiler"; }
    const char* GetToolDescription() const override
    {
        return "Where Arm's Mali Offline Compiler (malioc) is, which measures shaders on Mali GPUs (shader_cost, "
               "a .shader's Inspector): its path, version and the GPUs it knows. Give `path` to tell Deki where "
               "it is, when it is not on the PATH or where Arm's installer puts it; an empty `path` goes back "
               "to looking for it.";
    }
    const char* GetInputSchema() const override
    {
        return R"JSON({"type":"object","properties":{
"path":{"type":"string","description":"The malioc executable, e.g. C:/Program Files/Arm/Arm Performance Studio 2026.5/mali_offline_compiler/malioc.exe"}}})JSON";
    }
    bool Run(const DekiEditor::CliToolContext&, const std::string& argsJson, std::string& resultJson,
             std::string& error) override
    {
        const json args = json::parse(argsJson, nullptr, false);
        if (args.is_object() && args.contains("path"))
        {
            const std::string path = args.value("path", "");
            if (!path.empty() && !IsFile(path))
            {
                error = path + " is not a file";
                return false;
            }
            DekiEditor::EditorSettings::SetString(kPathSetting, path);
            s_MaliOfflineCompiler.source.Forget();
        }
        const json described = s_MaliOfflineCompiler.source.Describe();
        if (described.value("path", "").empty())
        {
            error = s_MaliOfflineCompiler.source.Missing();
            return false;
        }
        resultJson = described.dump();
        return true;
    }
};
REGISTER_EDITOR(MaliOfflineCompilerTool)

}  // namespace
}  // namespace DekiMali

#endif  // DEKI_EDITOR
