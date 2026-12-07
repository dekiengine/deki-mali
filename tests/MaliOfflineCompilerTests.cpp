// What deki-mali makes of Arm's Mali Offline Compiler (malioc), without
// malioc: the reports it writes, the GPU names that go on its command line,
// and which of several installs is run.
//
// The reports are malioc 2026.5's own for a Mali-G31, trimmed of the
// descriptions the parser does not read. A mistake here shows in a .shader's
// Inspector and in shader_cost as a cost in the wrong unit, a figure that
// is not there, or an editor that stops on a report it did not expect.
//
// The parser is private to the file that runs malioc, and nothing reaches
// it but a real malioc, so the file is compiled into this one; its build
// registration lists it nowhere else.

#include <gtest/gtest.h>

#include "editor/MaliOfflineCompiler.cpp"

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <utility>
#include <vector>

using DekiMali::FindUnder;
using DekiMali::IsSafeGpuName;
using DekiMali::ReadReport;

namespace
{

// A vertex shader: a tiler runs it as two parts, the position and the rest.
constexpr const char* kVertexReport = R"JSON({
 "producer": {"name":"Mali Offline Compiler","version":[2026,5,0]},
 "schema": {"name":"performance","version":2},
 "shaders": [
  {
   "attribute_streams": {"nonposition":[{"location":null,"symbol":"a"}],"position":[{"location":null,"symbol":"pos"}]},
   "driver": "r51p0-00rel0",
   "filename": "shader1.vert",
   "hardware": {
    "architecture": "Bifrost",
    "core": "Mali-G31",
    "pipelines": [
     {"display_name":"Arithmetic","name":"arithmetic"},
     {"display_name":"Load/Store","name":"load_store"},
     {"display_name":"Texture","name":"texture"},
     {"display_name":"Varying","name":"varying"}
    ],
    "revision": "r0p0"
   },
   "notes": [],
   "properties": [{"display_name":"Has uniform computation","name":"has_uniform_computation","value":false}],
   "shader": {"api":"OpenGL ES","type":"Vertex"},
   "variants": [
    {
     "name": "Position",
     "performance": {
      "longest_path_cycles": {"bound_pipelines":["arithmetic"],"cycle_count":[2.125,1.0,0.0]},
      "pipelines": ["arithmetic","load_store","texture"],
      "shortest_path_cycles": {"bound_pipelines":["arithmetic"],"cycle_count":[2.125,1.0,0.0]},
      "total_cycles": {"bound_pipelines":["arithmetic"],"cycle_count":[2.125,1.0,0.0]}
     },
     "properties": [
      {"display_name":"Work Registers Used","name":"work_registers_used","value":32},
      {"display_name":"Thread Occupancy","name":"thread_occupancy","value":100},
      {"display_name":"Uniform Registers Used","name":"uniform_registers_used","value":24},
      {"display_name":"Stack Size","name":"stack_size","value":0},
      {"display_name":"Has Stack Spilling","name":"has_stack_spilling","value":false},
      {"display_name":"Stack Spill Size (bytes)","name":"stack_spill_bytes","value":0},
      {"display_name":"Stack Alloca Size (bytes)","name":"stack_alloca_bytes","value":0},
      {"display_name":"16-bit Arithmetic","name":"fp16_arithmetic","value":0}
     ]
    },
    {
     "name": "Varying",
     "performance": {
      "longest_path_cycles": {"bound_pipelines":["load_store"],"cycle_count":[0.0,3.0,0.0]},
      "pipelines": ["arithmetic","load_store","texture"],
      "shortest_path_cycles": {"bound_pipelines":["load_store"],"cycle_count":[0.0,3.0,0.0]},
      "total_cycles": {"bound_pipelines":["load_store"],"cycle_count":[0.0,3.0,0.0]}
     },
     "properties": [
      {"display_name":"Work Registers Used","name":"work_registers_used","value":7},
      {"display_name":"Thread Occupancy","name":"thread_occupancy","value":100},
      {"display_name":"Uniform Registers Used","name":"uniform_registers_used","value":24},
      {"display_name":"Stack Size","name":"stack_size","value":0},
      {"display_name":"Has Stack Spilling","name":"has_stack_spilling","value":false},
      {"display_name":"Stack Spill Size (bytes)","name":"stack_spill_bytes","value":0},
      {"display_name":"Stack Alloca Size (bytes)","name":"stack_alloca_bytes","value":0},
      {"display_name":"16-bit Arithmetic","name":"fp16_arithmetic","value":null}
     ]
    }
   ],
   "warnings": []
  }
 ]
})JSON";

// A fragment shader looping a uniform number of times: malioc cannot count
// its longest path. Its units come in another order than the hardware lists
// them.
constexpr const char* kLoopReport = R"JSON({
 "producer": {"name":"Mali Offline Compiler","version":[2026,5,0]},
 "schema": {"name":"performance","version":2},
 "shaders": [
  {
   "driver": "r51p0-00rel0",
   "filename": "shader1.frag",
   "hardware": {
    "architecture": "Bifrost",
    "core": "Mali-G31",
    "pipelines": [
     {"display_name":"Arithmetic","name":"arithmetic"},
     {"display_name":"Load/Store","name":"load_store"},
     {"display_name":"Texture","name":"texture"},
     {"display_name":"Varying","name":"varying"}
    ],
    "revision": "r0p0"
   },
   "notes": [],
   "properties": [{"display_name":"Has uniform computation","name":"has_uniform_computation","value":false}],
   "shader": {"api":"OpenGL ES","type":"Fragment"},
   "variants": [
    {
     "name": "Main",
     "performance": {
      "longest_path_cycles": {"bound_pipelines":[null],"cycle_count":[null,null,null,null]},
      "pipelines": ["arithmetic","load_store","varying","texture"],
      "shortest_path_cycles": {"bound_pipelines":["arithmetic"],"cycle_count":[1.0,0.0,0.0,0.0]},
      "total_cycles": {"bound_pipelines":["arithmetic"],"cycle_count":[1.875,0.0,0.25,0.5]}
     },
     "properties": [
      {"display_name":"Work Registers Used","name":"work_registers_used","value":18},
      {"display_name":"Thread Occupancy","name":"thread_occupancy","value":100},
      {"display_name":"16-bit Arithmetic","name":"fp16_arithmetic","value":0}
     ]
    }
   ],
   "warnings": []
  }
 ]
})JSON";

// A fragment shader that does not compile; malioc exits 1 with this.
constexpr const char* kErrorReport = R"JSON({
 "producer": {"name":"Mali Offline Compiler","version":[2026,5,0]},
 "schema": {"name":"error","version":0},
 "shaders": [
  {
   "driver": "r51p0-00rel0",
   "errors": ["0:4: L0002: Undeclared variable 'undefinedThing'"],
   "filename": "shader1.frag",
   "hardware": {"architecture":"Bifrost","core":"Mali-G31","revision":"r0p0"},
   "shader": {"api":"OpenGL ES","type":"Fragment"},
   "warnings": []
  }
 ]
})JSON";

using Units = std::vector<std::pair<std::string, float>>;

// A folder of its own under the temp directory, gone at the end of the test.
struct TempDir
{
    fs::path path;

    TempDir()
    {
        std::random_device random;
        path = fs::temp_directory_path() / ("deki-mali-tests-" + std::to_string(random()));
        fs::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }

    void Touch(const fs::path& relative) const
    {
        fs::create_directories((path / relative).parent_path());
        std::ofstream(path / relative) << "";
    }
};

}  // namespace

// A part's cycles are those of the unit that bounds it, not the first unit
// malioc lists: the rest of a vertex shader waits on load/store, whose
// column is the second.
TEST(MaliReport, CyclesAreThoseOfTheUnitThatBoundsThem)
{
    const DekiRendering::ShaderStageCost stage = ReadReport(kVertexReport);
    ASSERT_TRUE(stage.measured) << stage.error;
    ASSERT_EQ(stage.parts.size(), 2u);

    EXPECT_EQ(stage.parts[0].name, "Position");
    EXPECT_FLOAT_EQ(stage.parts[0].total, 2.125f);
    EXPECT_EQ(stage.parts[1].name, "Varying");
    EXPECT_FLOAT_EQ(stage.parts[1].shortest, 3.0f);
    EXPECT_FLOAT_EQ(stage.parts[1].longest, 3.0f);
    EXPECT_FLOAT_EQ(stage.parts[1].total, 3.0f);
}

// Units are shown by the names malioc shows, in lower case ("load/store",
// not its id "load_store"), and each unit's cycles are paired by the
// variant's own order of units, which is not the hardware's.
TEST(MaliReport, UnitsAreNamedAsMaliocShowsThemAndPairedInTheVariantsOrder)
{
    const DekiRendering::ShaderStageCost vertex = ReadReport(kVertexReport);
    ASSERT_EQ(vertex.parts.size(), 2u);
    EXPECT_EQ(vertex.parts[1].bound, "load/store");
    EXPECT_EQ(vertex.parts[1].units, (Units{ { "arithmetic", 0.0f }, { "load/store", 3.0f }, { "texture", 0.0f } }));

    const DekiRendering::ShaderStageCost fragment = ReadReport(kLoopReport);
    ASSERT_EQ(fragment.parts.size(), 1u);
    EXPECT_EQ(fragment.parts[0].units,
              (Units{ { "arithmetic", 1.875f }, { "load/store", 0.0f }, { "varying", 0.25f }, { "texture", 0.5f } }));
}

// Through a loop malioc cannot count, the longest path is unknown, not free;
// the rest of the report is still read.
TEST(MaliReport, ALoopMaliocCannotCountLeavesTheLongestPathUnknown)
{
    const DekiRendering::ShaderStageCost stage = ReadReport(kLoopReport);
    ASSERT_TRUE(stage.measured) << stage.error;
    ASSERT_EQ(stage.parts.size(), 1u);
    EXPECT_LT(stage.parts[0].longest, 0.0f);
    EXPECT_FLOAT_EQ(stage.parts[0].shortest, 1.0f);
    EXPECT_FLOAT_EQ(stage.parts[0].total, 1.875f);
    EXPECT_EQ(stage.parts[0].bound, "arithmetic");
}

// A figure malioc gives as null (the 16-bit share of a part with no
// arithmetic) stays unknown, and each part keeps its own figures.
TEST(MaliReport, AFigureGivenAsNullStaysUnknown)
{
    DekiRendering::ShaderStageCost stage;
    ASSERT_NO_THROW(stage = ReadReport(kVertexReport));
    ASSERT_EQ(stage.parts.size(), 2u);
    EXPECT_EQ(stage.parts[0].registers, 32);
    EXPECT_EQ(stage.parts[0].occupancy, 100);
    EXPECT_EQ(stage.parts[0].halfPrecision, 0);
    EXPECT_EQ(stage.parts[1].registers, 7);
    EXPECT_EQ(stage.parts[1].halfPrecision, -1);
}

// A shader that does not compile shows malioc's own words for why.
TEST(MaliReport, AShaderThatDoesNotCompileGivesMaliocsErrors)
{
    const DekiRendering::ShaderStageCost stage = ReadReport(kErrorReport);
    EXPECT_FALSE(stage.measured);
    EXPECT_TRUE(stage.parts.empty());
    EXPECT_NE(stage.error.find("Undeclared variable 'undefinedThing'"), std::string::npos) << stage.error;
}

// Output that is no report at all is an error with what malioc said, not
// an exception: Measure runs off the main thread, where one would end the
// editor.
TEST(MaliReport, OutputThatIsNoReportIsAnErrorNotAnException)
{
    const std::string output = "ERROR:\n   NotAGpu is an invalid target core.\n";
    DekiRendering::ShaderStageCost stage;
    ASSERT_NO_THROW(stage = ReadReport(output));
    EXPECT_FALSE(stage.measured);
    EXPECT_NE(stage.error.find("NotAGpu is an invalid target core"), std::string::npos) << stage.error;
}

// The GPU name goes inside double quotes on a shell command line (cmd.exe or
// /bin/sh), so a name that could close the quotes or reach the shell is
// refused. Every name malioc 2026.5 lists must pass, "Mali G2" with its
// space too.
TEST(MaliGpuName, OnlyNamesThatStayInsideTheirQuotesAreAccepted)
{
    for (const char* name : { "Mali-G31", "Mali-G78AE", "Immortalis-G925", "Mali G2" })
    {
        EXPECT_TRUE(IsSafeGpuName(name)) << name;
    }
    for (const char* name : { "", "Mali-G31\" & calc & \"", "Mali-G31;reboot", "Mali|x", "Mali$(id)", "Mali`id`",
                              "%COMSPEC%", "Mali\nG31", "Mali>out" })
    {
        EXPECT_FALSE(IsSafeGpuName(name)) << name;
    }
    EXPECT_FALSE(IsSafeGpuName(std::string(65, 'G')));
}

// Of several Arm Performance Studios, the newest one's malioc is run first,
// so the newest GPUs are offered; a studio without malioc and a folder that
// is no studio are passed over.
TEST(MaliInstall, TheNewestStudiosMaliocComesFirst)
{
    TempDir arm;
    const fs::path tool = fs::path("mali_offline_compiler") / DekiMali::kExecutable;
    arm.Touch(fs::path("Arm Performance Studio 2026.4") / tool);
    arm.Touch(fs::path("Arm Performance Studio 2026.5") / tool);
    arm.Touch(fs::path("Arm Mobile Studio 2023.5") / tool);
    fs::create_directories(arm.path / "Arm Performance Studio 2026.6");  // installed without malioc
    arm.Touch(fs::path("Arm Development Studio") / tool);

    std::vector<fs::path> found;
    FindUnder(arm.path, found);
    ASSERT_EQ(found.size(), 3u);
    EXPECT_EQ(found[0], arm.path / "Arm Performance Studio 2026.5" / tool);
    EXPECT_EQ(found[1], arm.path / "Arm Performance Studio 2026.4" / tool);
    EXPECT_EQ(found[2], arm.path / "Arm Mobile Studio 2023.5" / tool);
}
