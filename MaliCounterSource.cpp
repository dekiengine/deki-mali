// The Mali's hardware counters for a development build's measurements
// (deki-rendering's GpuCounters.h): linked in, it adds itself, and reads
// nothing until a measurement asks. No scene setup.

#if defined(DEKI_DEVELOPMENT) && defined(__linux__) && !defined(DEKI_EDITOR)

#include "GpuCounters.h"  // from deki-rendering
#include "MaliCounters.h"

#include <dirent.h>

#include <cstdio>
#include <cstring>
#include <fstream>

namespace DekiMali
{
namespace
{

// Where each counter is in its block on a Mali-G31 (Bifrost, warps of four).
namespace G31
{
constexpr int kGpuActive = 6;
constexpr int kFragmentQueueActive = 10;
constexpr int kVertexQueueActive = 18;

constexpr int kTriangles = 6;
constexpr int kVisible = 11;
constexpr int kCulled = 12;
constexpr int kClipped = 13;
constexpr int kPositionShading = 21;
constexpr int kVaryingShading = 37;

constexpr int kFragmentActive = 4;
constexpr int kFragmentStarving = 8;
constexpr int kFragmentWarps = 9;
constexpr int kPartialWarps = 10;
constexpr int kQuadsRasterized = 11;
constexpr int kQuadsEarlyKilled = 14;
constexpr int kTiles = 18;
constexpr int kTilesUnchanged = 19;
constexpr int kComputeActive = 22;
constexpr int kExecuteActive = 26;
constexpr int kInstructions = 28;
constexpr int kTexelOperations = 43;
constexpr int kLoadStoreFirst = 44;
constexpr int kLoadStoreLast = 47;

constexpr int kReadBeats = 32;
constexpr int kWriteBeats = 47;

constexpr int kWarpThreads = 4;
}  // namespace G31

/// The GPU's clock now, in Hz, from its devfreq; 0 where there is none.
double GpuClock()
{
    DIR* dir = opendir("/sys/class/devfreq");
    if (!dir)
    {
        return 0.0;
    }
    double hz = 0.0;
    while (dirent* entry = readdir(dir))
    {
        if (std::strstr(entry->d_name, "gpu") || std::strstr(entry->d_name, "mali"))
        {
            std::ifstream file(std::string("/sys/class/devfreq/") + entry->d_name + "/cur_freq");
            if (file >> hz)
            {
                break;
            }
        }
    }
    closedir(dir);
    return hz;
}

class MaliCounterSource : public DekiRendering::GpuCounterSource
{
public:
    MaliCounterSource() { DekiRendering::AddGpuCounterSource(this); }
    ~MaliCounterSource() override { DekiRendering::RemoveGpuCounterSource(this); }

    bool Start(std::string& error) override { return m_Reader.Open(error); }
    void Stop() override { m_Reader.Close(); }

    bool Take(uint32_t frames, uint32_t pixels, std::string& gpu, std::vector<DekiRendering::GpuCounter>& out) override
    {
        MaliSample sample;
        if (frames == 0 || !m_Reader.Sample(sample))
        {
            return false;
        }
        using namespace G31;
        gpu = m_Reader.Name();
        const double perFrame = 1.0 / frames;
        const auto fe = [&](int slot) { return sample.At(MaliBlock::FrontEnd, slot) * perFrame; };
        const auto tiler = [&](int slot) { return sample.At(MaliBlock::Tiler, slot) * perFrame; };
        const auto core = [&](int slot) { return sample.At(MaliBlock::Core, slot) * perFrame; };
        const auto memory = [&](int slot) { return sample.At(MaliBlock::Memory, slot) * perFrame; };
        const auto share = [](double part, double whole) { return whole > 0.0 ? 100.0 * part / whole : 0.0; };
        const auto add = [&out](const char* name, double value, const char* unit)
        { out.push_back({ name, value, unit }); };

        const double active = fe(kGpuActive);
        const double clock = GpuClock();
        const double frameCycles =
            clock > 0.0 && sample.nanoseconds ? clock * sample.nanoseconds * 1e-9 * perFrame : 0.0;
        add("GPU busy cycles", active, "cycles");
        if (frameCycles > 0.0)
        {
            add("GPU busy", share(active, frameCycles), "%");
            add("GPU clock", clock * 1e-6, "MHz");
        }
        add("Pixel work cycles", fe(kFragmentQueueActive), "cycles");
        add("Vertex work cycles", fe(kVertexQueueActive), "cycles");

        const double cores = m_Reader.Cores() > 0 ? m_Reader.Cores() : 1;
        const double executing = core(kExecuteActive);
        add("Shader core: pixels", core(kFragmentActive) / cores, "cycles");
        add("Shader core: vertices", core(kComputeActive) / cores, "cycles");
        add("Shader core: running shaders", executing / cores, "cycles");
        add("Shader core: waiting for pixels", core(kFragmentStarving) / cores, "cycles");
        add("Instructions", core(kInstructions), "");
        add("Texel filter operations", core(kTexelOperations), "");
        double loadStore = 0.0;
        for (int slot = kLoadStoreFirst; slot <= kLoadStoreLast; ++slot)
        {
            loadStore += core(slot);
        }
        add("Load/store cycles", loadStore, "cycles");

        const double screen = pixels > 0 ? pixels : 1;
        const double threads = core(kFragmentWarps) * kWarpThreads;
        add("Pixels shaded", threads, "");
        add("Pixels shaded per screen pixel", threads / screen, "x");
        add("Rasterized per screen pixel", core(kQuadsRasterized) * 4.0 / screen, "x");
        add("Quads killed by early depth test", share(core(kQuadsEarlyKilled), core(kQuadsRasterized)), "%");
        add("Partly filled warps", share(core(kPartialWarps), core(kFragmentWarps)), "%");
        add("Shader cycles per screen pixel", executing / screen, "cycles");
        add("Tiles left unwritten (unchanged)", share(core(kTilesUnchanged), core(kTiles)), "%");

        add("Triangles", tiler(kTriangles), "");
        add("Triangles visible", tiler(kVisible), "");
        add("Triangles culled", tiler(kCulled), "");
        add("Triangles clipped", tiler(kClipped), "");
        add("Position shading requests", tiler(kPositionShading), "");
        add("Varying shading requests", tiler(kVaryingShading), "");

        const double beat = m_Reader.BusBytes();
        add("Memory read", memory(kReadBeats) * beat / (1024.0 * 1024.0), "MB");
        add("Memory written", memory(kWriteBeats) * beat / (1024.0 * 1024.0), "MB");
        return true;
    }

private:
    MaliCounterReader m_Reader;
};

MaliCounterSource s_Source;

}  // namespace
}  // namespace DekiMali

#endif
